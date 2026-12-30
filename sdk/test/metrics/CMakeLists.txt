# Copyright The OpenTelemetry Authors
# SPDX-License-Identifier: Apache-2.0

add_library(metrics_common_test_utils common.cc)
target_link_libraries(metrics_common_test_utils opentelemetry_metrics)

foreach(
  testname
  meter_config_test
  meter_provider_set_test
  meter_provider_sdk_test
  meter_test
  view_registry_test
  aggregation_test
  sum_aggregation_test
  histogram_aggregation_test
  attributes_processor_test
  attributes_hashmap_test
  base2_exponential_histogram_indexer_test
  circular_buffer_counter_test
  cardinality_limit_test
  histogram_test
  sync_metric_storage_counter_test
  sync_metric_storage_gauge_test
  sync_metric_storage_histogram_test
  sync_metric_storage_up_down_counter_test
  async_metric_storage_test
  multi_metric_storage_test
  observer_result_test
  sync_instruments_test
  async_instruments_test
  metric_collector_test
  metric_reader_test
  observable_registry_test
  periodic_exporting_metric_reader_test
  instrument_metadata_validator_test
  metric_test_stress
  instrument_descriptor_test)
  add_executable(${testname} "${testname}.cc")
  target_link_libraries(
    ${testname}
    ${GTEST_BOTH_LIBRARIES}
    ${GMOCK_LIB}
    ${CMAKE_THREAD_LIBS_INIT}
    metrics_common_test_utils
    opentelemetry_resources
    opentelemetry_test_common)
  target_compile_definitions(${testname} PRIVATE UNIT_TESTING)
  gtest_add_tests(
    TARGET ${testname}
    TEST_PREFIX metrics.
    TEST_LIST ${testname})
endforeach()

set_tests_properties(
  metrics.MeterProvider.ConstructionFailureDiagnosticsAllowProviderReentry
  PROPERTIES TIMEOUT 10)

if(NOT (WIN32 AND BUILD_SHARED_LIBS))
  add_executable(attributes_hashmap_allocation_test
                 attributes_hashmap_allocation_test.cc)
  target_link_libraries(attributes_hashmap_allocation_test
                        ${GTEST_BOTH_LIBRARIES} opentelemetry_metrics)
  gtest_add_tests(TARGET attributes_hashmap_allocation_test
                  TEST_PREFIX metrics.)
endif()

if(OPENTELEMETRY_ABI_VERSION_NO GREATER_EQUAL 2)
  add_executable(multi_observer_test multi_observer_test.cc)
  target_link_libraries(
    multi_observer_test ${GTEST_BOTH_LIBRARIES} ${GMOCK_LIB}
    ${CMAKE_THREAD_LIBS_INIT} metrics_common_test_utils opentelemetry_resources)
  target_compile_definitions(multi_observer_test PRIVATE UNIT_TESTING)
  gtest_add_tests(
    TARGET multi_observer_test
    TEST_PREFIX metrics.
    TEST_LIST multi_observer_test)

  if(OTELCPP_WITH_METRICS_BOUND_INSTRUMENTS_PREVIEW)
    add_executable(bound_sync_instruments_test bound_sync_instruments_test.cc)
    target_link_libraries(
      bound_sync_instruments_test
      PRIVATE ${GTEST_BOTH_LIBRARIES} ${GMOCK_LIB} ${CMAKE_THREAD_LIBS_INIT}
              metrics_common_test_utils opentelemetry_resources)
    target_compile_definitions(bound_sync_instruments_test PRIVATE UNIT_TESTING)
    gtest_add_tests(
      TARGET bound_sync_instruments_test
      TEST_PREFIX metrics.
      TEST_LIST bound_sync_instruments_test)
  endif()
endif()

if(OTELCPP_WITH_BENCHMARK)
  add_executable(attributes_processor_benchmark
                 attributes_processor_benchmark.cc)
  target_link_libraries(attributes_processor_benchmark benchmark::benchmark
                        ${CMAKE_THREAD_LIBS_INIT} opentelemetry_common)

  add_executable(attributes_hashmap_benchmark attributes_hashmap_benchmark.cc)
  target_link_libraries(
    attributes_hashmap_benchmark benchmark::benchmark ${CMAKE_THREAD_LIBS_INIT}
    opentelemetry_metrics opentelemetry_common)

  add_executable(base2_exponential_histogram_indexer_benchmark
                 base2_exponential_histogram_indexer_benchmark.cc)
  target_link_libraries(
    base2_exponential_histogram_indexer_benchmark benchmark::benchmark
    opentelemetry_metrics ${CMAKE_THREAD_LIBS_INIT} opentelemetry_common)

  add_executable(circular_buffer_counter_benchmark
                 circular_buffer_counter_benchmark.cc)
  target_link_libraries(
    circular_buffer_counter_benchmark benchmark::benchmark
    opentelemetry_metrics ${CMAKE_THREAD_LIBS_INIT} opentelemetry_common)

  add_executable(histogram_aggregation_benchmark
                 histogram_aggregation_benchmark.cc)
  target_link_libraries(
    histogram_aggregation_benchmark benchmark::benchmark
    ${CMAKE_THREAD_LIBS_INIT} metrics_common_test_utils opentelemetry_common
    opentelemetry_resources)

  add_executable(measurements_benchmark measurements_benchmark.cc)
  target_link_libraries(
    measurements_benchmark benchmark::benchmark opentelemetry_metrics
    opentelemetry_resources ${CMAKE_THREAD_LIBS_INIT} opentelemetry_common)
  add_executable(sync_instruments_benchmark sync_instruments_benchmark.cc)
  target_link_libraries(
    sync_instruments_benchmark benchmark::benchmark opentelemetry_metrics
    opentelemetry_resources ${CMAKE_THREAD_LIBS_INIT} opentelemetry_common)
  add_executable(instrument_metadata_validator_benchmark
                 instrument_metadata_validator_benchmark.cc)
  target_link_libraries(
    instrument_metadata_validator_benchmark benchmark::benchmark
    opentelemetry_metrics ${CMAKE_THREAD_LIBS_INIT} opentelemetry_common)
  add_executable(sum_aggregation_benchmark sum_aggregation_benchmark.cc)
  target_link_libraries(
    sum_aggregation_benchmark benchmark::benchmark ${CMAKE_THREAD_LIBS_INIT}
    metrics_common_test_utils opentelemetry_common opentelemetry_resources)
endif()

if(OTELCPP_WITH_METRICS_EXEMPLAR_PREVIEW)
  add_subdirectory(exemplar)
endif()
