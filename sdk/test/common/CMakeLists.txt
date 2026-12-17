# Copyright The OpenTelemetry Authors
# SPDX-License-Identifier: Apache-2.0

foreach(
  testname
  wildcard_match_test
  random_test
  fast_random_number_generator_test
  atomic_unique_ptr_test
  circular_buffer_range_test
  circular_buffer_test
  empty_attributes_test
  attribute_utils_test
  attributemap_hash_test
  global_log_handle_test
  global_log_handle_singleton_lifetime_test
  env_var_test)

  add_executable(${testname} "${testname}.cc")
  target_link_libraries(
    ${testname} ${GTEST_BOTH_LIBRARIES} ${CMAKE_THREAD_LIBS_INIT}
    opentelemetry_common opentelemetry_trace)

  gtest_add_tests(
    TARGET ${testname}
    TEST_PREFIX trace.
    TEST_LIST ${testname})
endforeach()

add_executable(base64_test base64_test.cc)
target_link_libraries(base64_test ${GTEST_BOTH_LIBRARIES} opentelemetry_common)
gtest_add_tests(
  TARGET base64_test
  TEST_PREFIX common.
  TEST_LIST base64_test)

add_executable(random_fork_test random_fork_test.cc)
target_link_libraries(random_fork_test opentelemetry_common)
add_test(random_fork_test random_fork_test)

if(OTELCPP_WITH_BENCHMARK)
  add_executable(base64_benchmark base64_benchmark.cc)
  target_link_libraries(base64_benchmark benchmark::benchmark
                        ${CMAKE_THREAD_LIBS_INIT} opentelemetry_common)

  add_executable(random_benchmark random_benchmark.cc)
  target_link_libraries(random_benchmark benchmark::benchmark
                        ${CMAKE_THREAD_LIBS_INIT} opentelemetry_common)

  add_executable(circular_buffer_benchmark circular_buffer_benchmark.cc)
  target_link_libraries(circular_buffer_benchmark benchmark::benchmark
                        ${CMAKE_THREAD_LIBS_INIT} opentelemetry_common)

  add_executable(attributemap_hash_benchmark attributemap_hash_benchmark.cc)
  target_link_libraries(attributemap_hash_benchmark benchmark::benchmark
                        ${CMAKE_THREAD_LIBS_INIT} opentelemetry_common)
endif()

# Executable allocation overrides cannot intercept Windows DLL allocations.
if(NOT (WIN32 AND BUILD_SHARED_LIBS))
  add_executable(provider_initialization_test provider_initialization_test.cc)
  target_link_libraries(
    provider_initialization_test ${GTEST_BOTH_LIBRARIES} opentelemetry_trace
    opentelemetry_logs opentelemetry_metrics)
  gtest_add_tests(TARGET provider_initialization_test TEST_PREFIX common.)

  add_executable(global_log_handle_default_allocation_test
                 global_log_handle_default_allocation_test.cc)
  target_link_libraries(global_log_handle_default_allocation_test
                        ${GTEST_BOTH_LIBRARIES} opentelemetry_common)
  gtest_add_tests(TARGET global_log_handle_default_allocation_test TEST_PREFIX
                  common.)
endif()
