# sinter_tests: unit tests for every module (doctest). Run: ctest --preset debug
# To add tests: create tests/<module>/test_<thing>.cpp and list it below.

add_executable(sinter_tests
  test_main.cpp
  common/test_spsc_queue.cpp
  common/test_realtime_guard.cpp)
sinter_configure_target(sinter_tests)

target_link_libraries(sinter_tests PRIVATE sinter_common doctest::doctest)

add_test(NAME sinter_tests COMMAND sinter_tests)
