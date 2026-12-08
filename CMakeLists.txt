cmake_minimum_required(VERSION 3.16)
project(stormsynth VERSION 1.0.0 DESCRIPTION "Procedural weather audio (rain, wind, thunder, surf, sand, snow)" LANGUAGES CXX)

# ------------------------------------------------------------------------------------------------ options
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(STORMSYNTH_IS_TOP_LEVEL ON)
else()
  set(STORMSYNTH_IS_TOP_LEVEL OFF)
endif()

option(STORMSYNTH_BUILD_TESTS    "Build the unit tests (doctest) and register them with ctest" ${STORMSYNTH_IS_TOP_LEVEL})
option(STORMSYNTH_BUILD_EXAMPLES "Build the examples"                                          ${STORMSYNTH_IS_TOP_LEVEL})
option(STORMSYNTH_BUILD_BENCH    "Build tools/bench.cpp (CPU cost per preset)"                 OFF)
option(STORMSYNTH_WERROR         "Treat warnings as errors in the tests"                       ON)
option(STORMSYNTH_NO_FTZ         "Define STORMSYNTH_NO_FTZ (skip the SSE flush-to-zero path)"  OFF)
option(STORMSYNTH_INSTALL        "Generate install rules"                                      ${STORMSYNTH_IS_TOP_LEVEL})

if(STORMSYNTH_IS_TOP_LEVEL AND NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)   # the tests render minutes of audio
endif()

# ------------------------------------------------------------------------------------------------ the library
# Header-only: add_subdirectory() this project (or find_package after installing) and link stormsynth::stormsynth.
# Exactly one .cpp must `#define STORMSYNTH_IMPLEMENTATION` before including stormsynth.h.
add_library(stormsynth INTERFACE)
add_library(stormsynth::stormsynth ALIAS stormsynth)
target_include_directories(stormsynth INTERFACE
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_compile_features(stormsynth INTERFACE cxx_std_17)
if(STORMSYNTH_NO_FTZ)
  target_compile_definitions(stormsynth INTERFACE STORMSYNTH_NO_FTZ)
endif()

# Strict warnings for our own targets.
function(stormsynth_warnings target werror)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    if(werror)
      target_compile_options(${target} PRIVATE /WX)
    endif()
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra)
    if(werror)
      target_compile_options(${target} PRIVATE -Werror)
    endif()
  endif()
endfunction()

# Libraries miniaudio needs for its (runtime-loaded) backends.
function(stormsynth_link_miniaudio target)
  if(APPLE)
    target_compile_definitions(${target} PRIVATE MA_NO_RUNTIME_LINKING)
    target_link_libraries(${target} PRIVATE "-framework CoreFoundation" "-framework CoreAudio" "-framework AudioToolbox")
  elseif(UNIX)
    find_package(Threads REQUIRED)
    target_link_libraries(${target} PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m)
  endif()
endfunction()

if(STORMSYNTH_BUILD_TESTS)
  enable_language(C)
  enable_testing()
  add_subdirectory(tests)
endif()

if(STORMSYNTH_BUILD_EXAMPLES)
  enable_language(C)
  add_subdirectory(examples)
endif()

if(STORMSYNTH_BUILD_BENCH)
  add_executable(stormsynth_bench tools/bench.cpp)
  target_link_libraries(stormsynth_bench PRIVATE stormsynth)
  stormsynth_warnings(stormsynth_bench OFF)
endif()

# ------------------------------------------------------------------------------------------------ install
if(STORMSYNTH_INSTALL)
  include(GNUInstallDirs)
  install(TARGETS stormsynth EXPORT stormsynthTargets INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(FILES include/stormsynth.h include/stormsynth_c.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(EXPORT stormsynthTargets NAMESPACE stormsynth:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/stormsynth)
  file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/stormsynthConfig.cmake"
    "include(\"\${CMAKE_CURRENT_LIST_DIR}/stormsynthTargets.cmake\")\n")
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/stormsynthConfig.cmake"
          DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/stormsynth)
endif()
