# Unit tests (doctest) + C API smoke test. impl.cpp holds STORMSYNTH_IMPLEMENTATION.
add_executable(stormsynth_tests
  impl.cpp test_main.cpp
  test_params.cpp test_macros.cpp test_continuity.cpp test_stress.cpp
  test_determinism.cpp test_serialize.cpp test_idle.cpp test_alloc.cpp test_ordering.cpp)
target_link_libraries(stormsynth_tests PRIVATE stormsynth)
target_include_directories(stormsynth_tests SYSTEM PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
stormsynth_warnings(stormsynth_tests ${STORMSYNTH_WERROR})

# The C test is compiled as C; the implementation comes from impl.cpp, so the link step must be C++.
add_executable(stormsynth_c_api_test c_api_test.c impl.cpp)
target_link_libraries(stormsynth_c_api_test PRIVATE stormsynth)
set_target_properties(stormsynth_c_api_test PROPERTIES LINKER_LANGUAGE CXX)
stormsynth_warnings(stormsynth_c_api_test ${STORMSYNTH_WERROR})

add_test(NAME unit   COMMAND stormsynth_tests "-tce=*stress*")
add_test(NAME stress COMMAND stormsynth_tests "-tc=*stress*")
add_test(NAME c_api  COMMAND stormsynth_c_api_test)
set_tests_properties(unit stress c_api PROPERTIES TIMEOUT 900)
