# Examples. Warnings are shown but not fatal here (miniaudio is a large third-party header).
add_executable(offline_render offline_render.cpp)
target_link_libraries(offline_render PRIVATE stormsynth)
stormsynth_warnings(offline_render OFF)

add_executable(c_api_example c_api_example.c storm_impl.cpp)
target_link_libraries(c_api_example PRIVATE stormsynth)
set_target_properties(c_api_example PROPERTIES LINKER_LANGUAGE CXX)
stormsynth_warnings(c_api_example OFF)

# Plays on the default audio device (not run by CI).
add_executable(miniaudio_play miniaudio_play.cpp)
target_link_libraries(miniaudio_play PRIVATE stormsynth)
target_include_directories(miniaudio_play SYSTEM PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
stormsynth_link_miniaudio(miniaudio_play)

# SDL3 is optional: only built when find_package can see it.
find_package(SDL3 CONFIG QUIET)
if(SDL3_FOUND)
  add_executable(sdl3_example sdl3_example.cpp)
  target_link_libraries(sdl3_example PRIVATE stormsynth SDL3::SDL3)
  stormsynth_warnings(sdl3_example OFF)
else()
  message(STATUS "stormsynth: SDL3 not found, skipping examples/sdl3_example")
endif()
