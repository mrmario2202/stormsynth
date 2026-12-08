# Builds the stormsynth browser demo into demo/dist/ (Emscripten standalone wasm + static files).
#   pwsh ./demo/build.ps1      (or powershell -File demo\build.ps1)
# Needs Emscripten $EmsdkVersion. Finds em++ on PATH, else in $env:EMSDK or ~\emsdk.
# Fails if the gzipped site is larger than 1 MB.
$ErrorActionPreference = 'Stop'
$EmsdkVersion = '4.0.10'          # keep in sync with .github/workflows/pages.yml
$MaxGzBytes = 1048576

$Here = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $Here
$Dist = Join-Path $Here 'dist'

# ---- locate em++ -------------------------------------------------------------------------------
if (-not (Get-Command em++ -ErrorAction SilentlyContinue)) {
  $ed = if ($env:EMSDK) { $env:EMSDK } else { Join-Path $HOME 'emsdk' }
  if (Test-Path (Join-Path $ed 'upstream\emscripten')) {
    $env:EMSDK = $ed
    if (-not $env:EM_CONFIG) { $env:EM_CONFIG = Join-Path $ed '.emscripten' }
    $extra = @($ed, (Join-Path $ed 'upstream\emscripten'), (Join-Path $ed 'upstream\bin'))
    $extra += Get-ChildItem (Join-Path $ed 'node') -Directory -ErrorAction SilentlyContinue | ForEach-Object { Join-Path $_.FullName 'bin' }
    $extra += Get-ChildItem (Join-Path $ed 'node') -Directory -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName }
    $extra += Get-ChildItem (Join-Path $ed 'python') -Directory -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName }
    $env:PATH = (($extra | Where-Object { Test-Path $_ }) -join [IO.Path]::PathSeparator) + [IO.Path]::PathSeparator + $env:PATH
  }
}
$em = Get-Command em++ -ErrorAction SilentlyContinue
if (-not $em) { throw "em++ not found. Install emsdk $EmsdkVersion (see demo/README.md) or put it on PATH." }
$ver = (& em++ --version | Select-Object -First 1)
Write-Host "using $ver (pinned: $EmsdkVersion)"
if ($ver -notmatch [regex]::Escape($EmsdkVersion)) { Write-Warning "Emscripten version differs from the pinned $EmsdkVersion" }

# ---- build -------------------------------------------------------------------------------------
New-Item -ItemType Directory -Force $Dist | Out-Null
foreach ($pat in '*.html', '*.css', '*.js', '*.wasm', '.nojekyll') {
  Get-ChildItem -Path $Dist -Filter $pat -Force -ErrorAction SilentlyContinue | Remove-Item -Force
}

$exports = '_storm_create,_storm_destroy,_storm_set_sample_rate,_storm_reset,_storm_version,_storm_set_preset,' +
  '_storm_set_default_fade,_storm_set_macro,_storm_get_macro,_storm_get_macro_target,_storm_set_param,_storm_get_param,' +
  '_storm_get_param_target,_storm_set_muffle,_storm_set_duck,_storm_set_master_gain,_storm_trigger_thunder,' +
  '_storm_set_thunder_auto,_storm_render,_storm_idle,_storm_serialize,_storm_deserialize,_storm_preset_count,' +
  '_storm_preset_name,_storm_preset_description,_storm_preset_from_name,_storm_param_count,_storm_param_info,' +
  '_storm_macro_count,_storm_macro_info,_storm_demo_audio,_storm_demo_audio_frames,_storm_demo_text,' +
  '_storm_demo_text_capacity'

& em++ -O3 -std=c++17 -fno-exceptions -fno-rtti -DNDEBUG -Wall -I../include src/wasm_entry.cpp `
  -o (Join-Path $Dist 'stormsynth.wasm') `
  -sSTANDALONE_WASM --no-entry -sFILESYSTEM=0 `
  -sINITIAL_MEMORY=2097152 -sALLOW_MEMORY_GROWTH=0 -sSTACK_SIZE=131072 -sMALLOC=emmalloc `
  "-sEXPORTED_FUNCTIONS=$exports"
if ($LASTEXITCODE -ne 0) { throw "em++ failed ($LASTEXITCODE)" }

foreach ($f in 'index.html', 'style.css', 'app.js', 'engine.js', 'format.js', 'worklet.js', 'wavworker.js') {
  Copy-Item (Join-Path $Here "web\$f") $Dist -Force
}
New-Item -ItemType File -Force (Join-Path $Dist '.nojekyll') | Out-Null

# ---- sizes -------------------------------------------------------------------------------------
function Get-GzipSize([string]$path) {
  $ms = New-Object IO.MemoryStream
  $gz = New-Object IO.Compression.GZipStream($ms, [IO.Compression.CompressionLevel]::Optimal)
  $bytes = [IO.File]::ReadAllBytes($path)
  $gz.Write($bytes, 0, $bytes.Length); $gz.Close()
  return $ms.ToArray().Length
}
$total = 0
'{0,-18} {1,10} {2,10}' -f 'file', 'raw', 'gzip'
Get-ChildItem $Dist -File | Where-Object { $_.Name -ne '.nojekyll' } | ForEach-Object {
  $gz = Get-GzipSize $_.FullName
  $total += $gz
  '{0,-18} {1,10} {2,10}' -f $_.Name, $_.Length, $gz
}
'{0,-18} {1,10} {2,10}  ({3} KB)' -f 'TOTAL', '', $total, [int]($total / 1024)
if ($total -gt $MaxGzBytes) { throw "gzipped demo is $total bytes, over the $MaxGzBytes byte (1 MB) budget" }
Write-Host "ok: demo built in $Dist (serve with: python -m http.server -d demo/dist)"
