# Copyright The OpenTelemetry Authors
# SPDX-License-Identifier: Apache-2.0

add_library(
  opentelemetry_trace
  tracer_context.cc
  tracer_context_factory.cc
  tracer_provider.cc
  tracer_provider_factory.cc
  tracer.cc
  span.cc
  exporter.cc
  provider.cc
  batch_span_processor.cc
  batch_span_processor_factory.cc
  batch_span_processor_options.cc
  simple_processor_factory.cc
  span_data.cc
  span_limits.cc
  samplers/always_on_factory.cc
  samplers/always_off_factory.cc
  samplers/parent.cc
  samplers/parent_factory.cc
  samplers/probability.cc
  samplers/probability_factory.cc
  samplers/trace_id_ratio.cc
  samplers/trace_id_ratio_factory.cc
  samplers/ot_trace_state.cc
  samplers/composite_sampler.cc
  samplers/composite_sampler_factory.cc
  samplers/composable_probability.cc
  samplers/composable_parent_threshold.cc
  samplers/composable_rule_based.cc
  samplers/composable_annotating.cc
  samplers/rule_based_predicate.cc
  multi_recordable.cc
  random_id_generator.cc
  random_id_generator_factory.cc
  tracer_config.cc)

set_target_properties(opentelemetry_trace PROPERTIES EXPORT_NAME trace)
set_target_version(opentelemetry_trace)

target_link_libraries(
  opentelemetry_trace PUBLIC opentelemetry_common opentelemetry_resources
                             opentelemetry_instrumentation_scope)
otel_link_libatomic(opentelemetry_trace)

target_include_directories(
  opentelemetry_trace
  PUBLIC "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/sdk/include>")

if(OTELCPP_INSTALL)
  set(_trace_pc_extra_libs)
  if(OPENTELEMETRY_ATOMIC_LIB)
    list(APPEND _trace_pc_extra_libs ${OPENTELEMETRY_ATOMIC_LIB})
  endif()
  opentelemetry_add_pkgconfig(
    trace
    "OpenTelemetry SDK - Trace"
    "Components for exporting traces in the OpenTelemetry SDK."
    "opentelemetry_resources"
    "opentelemetry_instrumentation_scope"
    EXTRA_LIBS
    ${_trace_pc_extra_libs})
endif()
