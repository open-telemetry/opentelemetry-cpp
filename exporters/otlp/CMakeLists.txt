# Copyright The OpenTelemetry Authors
# SPDX-License-Identifier: Apache-2.0

include(${PROJECT_SOURCE_DIR}/cmake/pkgconfig.cmake)

if(protobuf_lib_type STREQUAL "STATIC_LIBRARY")
  set(OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE STATIC)
else()
  set(OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE)
endif()

#
# opentelemetry_otlp_common
#

add_library(opentelemetry_otlp_common ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE}
                                      src/otlp_environment.cc)
set_target_properties(opentelemetry_otlp_common PROPERTIES EXPORT_NAME
                                                           otlp_common)
set_target_version(opentelemetry_otlp_common)

target_include_directories(
  opentelemetry_otlp_common
  PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
         "$<INSTALL_INTERFACE:include>")

target_link_libraries(opentelemetry_otlp_common PUBLIC opentelemetry_common)

set(OPENTELEMETRY_OTLP_TARGETS opentelemetry_otlp_common)

#
# opentelemetry_otlp_recordable
#

add_library(
  opentelemetry_otlp_recordable
  ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_log_recordable.cc
  src/otlp_recordable.cc src/otlp_populate_attribute_utils.cc
  src/otlp_recordable_utils.cc src/otlp_metric_utils.cc)
set_target_properties(opentelemetry_otlp_recordable PROPERTIES EXPORT_NAME
                                                               otlp_recordable)
set_target_version(opentelemetry_otlp_recordable)

target_include_directories(
  opentelemetry_otlp_recordable
  PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
         "$<INSTALL_INTERFACE:include>")

list(APPEND OPENTELEMETRY_OTLP_TARGETS opentelemetry_otlp_recordable)

target_link_libraries(opentelemetry_otlp_recordable
                      PUBLIC opentelemetry_logs opentelemetry_metrics)

if(OTELCPP_WITH_OTLP_UTF8_VALIDITY AND TARGET utf8_range::utf8_validity)
  target_link_libraries(opentelemetry_otlp_recordable
                        PRIVATE utf8_range::utf8_validity)
  target_compile_definitions(opentelemetry_otlp_recordable
                             PRIVATE ENABLE_OTLP_UTF8_VALIDITY)
endif()

#
# opentelemetry_exporter_otlp_builder_utils
#

add_library(opentelemetry_exporter_otlp_builder_utils
            ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_builder_utils.cc)

set_target_properties(opentelemetry_exporter_otlp_builder_utils
                      PROPERTIES EXPORT_NAME otlp_builder_utils)
set_target_version(opentelemetry_exporter_otlp_builder_utils)

target_include_directories(
  opentelemetry_exporter_otlp_builder_utils
  PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
         "$<INSTALL_INTERFACE:include>")

target_link_libraries(
  opentelemetry_exporter_otlp_builder_utils
  PUBLIC opentelemetry_otlp_common opentelemetry_configuration_core)

if(OTELCPP_INSTALL)
  opentelemetry_add_pkgconfig(
    otlp_common "OpenTelemetry OTLP - Common"
    "Common environment variable reading for OTLP exporters."
    "opentelemetry_common")

  opentelemetry_add_pkgconfig(
    otlp_recordable
    "OpenTelemetry OTLP - Recordable"
    "OTLP recordable implementation for spans, metrics, and logs."
    "opentelemetry_trace opentelemetry_metrics opentelemetry_logs opentelemetry_resources opentelemetry_proto"
  )

  opentelemetry_add_pkgconfig(
    exporter_otlp_builder_utils "OpenTelemetry OTLP - Builder Utils"
    "Common utilities for OTLP exporter builders." "opentelemetry_otlp_common")
endif()

#
# opentelemetry_exporter_otlp_json_writer
#

add_library(opentelemetry_exporter_otlp_json_writer INTERFACE)

set_target_properties(opentelemetry_exporter_otlp_json_writer
                      PROPERTIES EXPORT_NAME otlp_json_writer)

target_include_directories(
  opentelemetry_exporter_otlp_json_writer
  INTERFACE "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
            "$<INSTALL_INTERFACE:include>")

target_link_libraries(opentelemetry_exporter_otlp_json_writer
                      INTERFACE opentelemetry_common)

set(OPENTELEMETRY_OTLP_JSON_WRITER_TARGETS
    opentelemetry_exporter_otlp_json_writer)

if(OTELCPP_WITH_JSON_WRITER_NLOHMANN)
  add_library(
    opentelemetry_exporter_otlp_json_writer_nlohmann
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_json_writer_nlohmann.cc)

  set_target_properties(opentelemetry_exporter_otlp_json_writer_nlohmann
                        PROPERTIES EXPORT_NAME otlp_json_writer_nlohmann)
  set_target_version(opentelemetry_exporter_otlp_json_writer_nlohmann)

  target_include_directories(
    opentelemetry_exporter_otlp_json_writer_nlohmann
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
           "$<INSTALL_INTERFACE:include>")

  target_link_libraries(
    opentelemetry_exporter_otlp_json_writer_nlohmann
    PUBLIC opentelemetry_common
    PRIVATE opentelemetry_sdk "$<BUILD_INTERFACE:nlohmann_json::nlohmann_json>")

  target_compile_definitions(opentelemetry_exporter_otlp_json_writer_nlohmann
                             PUBLIC ENABLE_JSON_WRITER_NLOHMANN)

  target_link_libraries(
    opentelemetry_exporter_otlp_json_writer
    INTERFACE opentelemetry_exporter_otlp_json_writer_nlohmann)

  list(APPEND OPENTELEMETRY_OTLP_JSON_WRITER_TARGETS
       opentelemetry_exporter_otlp_json_writer_nlohmann)
endif()

if(OTELCPP_INSTALL)
  set(OPENTELEMETRY_OTLP_JSON_WRITER_PC_REQUIRES "opentelemetry_common")
  if(OTELCPP_WITH_JSON_WRITER_NLOHMANN)
    string(APPEND OPENTELEMETRY_OTLP_JSON_WRITER_PC_REQUIRES
           " opentelemetry_exporter_otlp_json_writer_nlohmann")
  endif()

  opentelemetry_add_pkgconfig(
    exporter_otlp_json_writer "OpenTelemetry OTLP - JSON Writer"
    "Token-stream JSON writer interface."
    "${OPENTELEMETRY_OTLP_JSON_WRITER_PC_REQUIRES}")

  if(OTELCPP_WITH_JSON_WRITER_NLOHMANN)
    opentelemetry_add_pkgconfig(
      exporter_otlp_json_writer_nlohmann
      "OpenTelemetry OTLP - JSON Writer (nlohmann backend)"
      "The nlohmann-json backed default implementation of the JsonWriter interface."
      "opentelemetry_common")
  endif()
endif()

#
# opentelemetry_exporter_otlp_json_converter
#

add_library(opentelemetry_exporter_otlp_json_converter
            ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_json_converter.cc)

set_target_properties(opentelemetry_exporter_otlp_json_converter
                      PROPERTIES EXPORT_NAME otlp_json_converter)
set_target_version(opentelemetry_exporter_otlp_json_converter)

target_include_directories(
  opentelemetry_exporter_otlp_json_converter
  PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
         "$<INSTALL_INTERFACE:include>")

target_link_libraries(
  opentelemetry_exporter_otlp_json_converter
  PUBLIC opentelemetry_sdk opentelemetry_common
         opentelemetry_exporter_otlp_json_writer
         "$<BUILD_INTERFACE:opentelemetry_proto>"
  PRIVATE "$<INSTALL_INTERFACE:opentelemetry_proto>")

if(OTELCPP_INSTALL)
  opentelemetry_add_pkgconfig(
    exporter_otlp_json_converter
    "OpenTelemetry OTLP - JSON Converter"
    "Shared reflection-based protobuf-to-JSON converter for OTLP/JSON exporters."
    "opentelemetry_common opentelemetry_exporter_otlp_json_writer opentelemetry_proto"
  )
endif()

if(OTELCPP_WITH_OTLP_GRPC)
  if(NOT DEFINED grpc_lib_type)
    message(
      FATAL_ERROR "cmake/opentelemetry-proto.cmake should be included first")
  endif()
  if(grpc_lib_type STREQUAL "STATIC_LIBRARY" OR protobuf_lib_type STREQUAL
                                                "STATIC_LIBRARY")
    set(OPENTELEMETRY_OTLP_GRPC_CLIENT_LIB_TYPE STATIC)
  else()
    set(OPENTELEMETRY_OTLP_GRPC_CLIENT_LIB_TYPE)
  endif()

  #
  # opentelemetry_exporter_otlp_grpc_client
  #

  add_library(
    opentelemetry_exporter_otlp_grpc_client
    ${OPENTELEMETRY_OTLP_GRPC_CLIENT_LIB_TYPE} src/otlp_grpc_client.cc
    src/otlp_grpc_client_factory.cc src/otlp_grpc_utils.cc)
  set_target_properties(opentelemetry_exporter_otlp_grpc_client
                        PROPERTIES EXPORT_NAME otlp_grpc_client)
  set_target_version(opentelemetry_exporter_otlp_grpc_client)

  # Because opentelemetry_proto_grpc depends on gRPC, and gRPC can only be
  # linked in one dynamic library or executable (otherwise, there may be
  # conflicts with some global variables in certain versions of gRPC), we have
  # switched the link for opentelemetry_exporter_otlp_grpc_client into all
  # targets that depend on opentelemetry_proto_grpc.
  target_link_libraries(
    opentelemetry_exporter_otlp_grpc_client
    PUBLIC opentelemetry_common opentelemetry_otlp_common
           # gRPC::grpc++ must be linked before opentelemetry_proto_grpc.
           "$<BUILD_INTERFACE:opentelemetry_proto_grpc>"
    PRIVATE "$<INSTALL_INTERFACE:opentelemetry_proto_grpc>" gRPC::grpc++
            opentelemetry_ext)
  otel_link_libatomic(opentelemetry_exporter_otlp_grpc_client)

  get_target_property(GRPC_INCLUDE_DIRECTORY gRPC::grpc++
                      INTERFACE_INCLUDE_DIRECTORIES)
  if(GRPC_INCLUDE_DIRECTORY)
    target_include_directories(
      opentelemetry_exporter_otlp_grpc_client BEFORE
      PUBLIC "$<BUILD_INTERFACE:${GRPC_INCLUDE_DIRECTORY}>")
  endif()
  target_include_directories(
    opentelemetry_exporter_otlp_grpc_client
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
           "$<INSTALL_INTERFACE:include>")

  list(APPEND OPENTELEMETRY_OTLP_GRPC_TARGETS
       opentelemetry_exporter_otlp_grpc_client opentelemetry_proto_grpc)

  #
  # opentelemetry_exporter_otlp_grpc
  #

  add_library(
    opentelemetry_exporter_otlp_grpc
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_grpc_exporter.cc
    src/otlp_grpc_exporter_factory.cc src/otlp_grpc_exporter_options.cc)

  set_target_properties(opentelemetry_exporter_otlp_grpc
                        PROPERTIES EXPORT_NAME otlp_grpc_exporter)
  set_target_version(opentelemetry_exporter_otlp_grpc)

  target_link_libraries(
    opentelemetry_exporter_otlp_grpc
    PUBLIC opentelemetry_otlp_common opentelemetry_otlp_recordable
           opentelemetry_exporter_otlp_grpc_client)

  list(APPEND OPENTELEMETRY_OTLP_GRPC_TARGETS opentelemetry_exporter_otlp_grpc)

  #
  # opentelemetry_exporter_otlp_grpc_builder
  #

  add_library(
    opentelemetry_exporter_otlp_grpc_builder
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_grpc_span_builder.cc)

  set_target_properties(opentelemetry_exporter_otlp_grpc_builder
                        PROPERTIES EXPORT_NAME otlp_grpc_exporter_builder)
  set_target_version(opentelemetry_exporter_otlp_grpc_builder)

  target_include_directories(
    opentelemetry_exporter_otlp_grpc_builder
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
           "$<INSTALL_INTERFACE:include>")

  target_link_libraries(
    opentelemetry_exporter_otlp_grpc_builder
    PUBLIC opentelemetry_configuration_core opentelemetry_trace
    PRIVATE opentelemetry_exporter_otlp_grpc
            opentelemetry_exporter_otlp_builder_utils)

  list(APPEND OPENTELEMETRY_OTLP_GRPC_BUILDER_TARGETS
       opentelemetry_exporter_otlp_grpc_builder)

  #
  # opentelemetry_exporter_otlp_grpc_log
  #

  add_library(
    opentelemetry_exporter_otlp_grpc_log
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_grpc_log_record_exporter.cc
    src/otlp_grpc_log_record_exporter_factory.cc
    src/otlp_grpc_log_record_exporter_options.cc)

  set_target_properties(opentelemetry_exporter_otlp_grpc_log
                        PROPERTIES EXPORT_NAME otlp_grpc_log_record_exporter)
  set_target_version(opentelemetry_exporter_otlp_grpc_log)

  target_link_libraries(
    opentelemetry_exporter_otlp_grpc_log
    PUBLIC opentelemetry_otlp_common opentelemetry_otlp_recordable
           opentelemetry_exporter_otlp_grpc_client)

  list(APPEND OPENTELEMETRY_OTLP_GRPC_TARGETS
       opentelemetry_exporter_otlp_grpc_log)

  #
  # opentelemetry_exporter_otlp_grpc_log_builder
  #

  add_library(
    opentelemetry_exporter_otlp_grpc_log_builder
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_grpc_log_record_builder.cc)

  set_target_properties(
    opentelemetry_exporter_otlp_grpc_log_builder
    PROPERTIES EXPORT_NAME otlp_grpc_log_record_exporter_builder)
  set_target_version(opentelemetry_exporter_otlp_grpc_log_builder)

  target_include_directories(
    opentelemetry_exporter_otlp_grpc_log_builder
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
           "$<INSTALL_INTERFACE:include>")

  target_link_libraries(
    opentelemetry_exporter_otlp_grpc_log_builder
    PUBLIC opentelemetry_configuration_core opentelemetry_logs
    PRIVATE opentelemetry_exporter_otlp_grpc_log
            opentelemetry_exporter_otlp_builder_utils)

  list(APPEND OPENTELEMETRY_OTLP_GRPC_BUILDER_TARGETS
       opentelemetry_exporter_otlp_grpc_log_builder)

  #
  # opentelemetry_exporter_otlp_grpc_metrics
  #

  add_library(
    opentelemetry_exporter_otlp_grpc_metrics
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_grpc_metric_exporter.cc
    src/otlp_grpc_metric_exporter_factory.cc
    src/otlp_grpc_metric_exporter_options.cc)

  set_target_properties(opentelemetry_exporter_otlp_grpc_metrics
                        PROPERTIES EXPORT_NAME otlp_grpc_metrics_exporter)
  set_target_version(opentelemetry_exporter_otlp_grpc_metrics)

  target_link_libraries(
    opentelemetry_exporter_otlp_grpc_metrics
    PUBLIC opentelemetry_otlp_common opentelemetry_otlp_recordable
           opentelemetry_exporter_otlp_grpc_client)

  list(APPEND OPENTELEMETRY_OTLP_GRPC_TARGETS
       opentelemetry_exporter_otlp_grpc_metrics)

  #
  # opentelemetry_exporter_otlp_grpc_metric_builder
  #

  add_library(
    opentelemetry_exporter_otlp_grpc_metric_builder
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_grpc_push_metric_builder.cc)

  set_target_properties(
    opentelemetry_exporter_otlp_grpc_metric_builder
    PROPERTIES EXPORT_NAME otlp_grpc_metric_exporter_builder)
  set_target_version(opentelemetry_exporter_otlp_grpc_metric_builder)

  target_include_directories(
    opentelemetry_exporter_otlp_grpc_metric_builder
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
           "$<INSTALL_INTERFACE:include>")

  target_link_libraries(
    opentelemetry_exporter_otlp_grpc_metric_builder
    PUBLIC opentelemetry_configuration_core opentelemetry_metrics
    PRIVATE opentelemetry_exporter_otlp_grpc_metrics
            opentelemetry_exporter_otlp_builder_utils)

  list(APPEND OPENTELEMETRY_OTLP_GRPC_BUILDER_TARGETS
       opentelemetry_exporter_otlp_grpc_metric_builder)

  if(OTELCPP_INSTALL)
    opentelemetry_add_pkgconfig(
      exporter_otlp_grpc_client "OpenTelemetry OTLP - gRPC Client"
      "gRPC client for OTLP protocol." "opentelemetry_api opentelemetry_common"
      EXTRA_LIBS ${OPENTELEMETRY_ATOMIC_LIB})

    opentelemetry_add_pkgconfig(
      exporter_otlp_grpc
      "OpenTelemetry OTLP - gRPC Span Exporter"
      "Exports trace spans via OTLP gRPC."
      "opentelemetry_otlp_common opentelemetry_otlp_recordable opentelemetry_exporter_otlp_grpc_client"
    )

    opentelemetry_add_pkgconfig(
      exporter_otlp_grpc_builder
      "OpenTelemetry OTLP - gRPC Span Builder"
      "Builder for OTLP gRPC span exporter."
      "opentelemetry_exporter_otlp_grpc opentelemetry_exporter_otlp_builder_utils opentelemetry_configuration_core"
    )

    opentelemetry_add_pkgconfig(
      exporter_otlp_grpc_log
      "OpenTelemetry OTLP - gRPC Log Exporter"
      "Exports log records via OTLP gRPC."
      "opentelemetry_otlp_common opentelemetry_otlp_recordable opentelemetry_exporter_otlp_grpc_client"
    )

    opentelemetry_add_pkgconfig(
      exporter_otlp_grpc_log_builder
      "OpenTelemetry OTLP - gRPC Log Builder"
      "Builder for OTLP gRPC log record exporter."
      "opentelemetry_exporter_otlp_grpc_log opentelemetry_exporter_otlp_builder_utils opentelemetry_configuration_core"
    )

    opentelemetry_add_pkgconfig(
      exporter_otlp_grpc_metrics
      "OpenTelemetry OTLP - gRPC Metric Exporter"
      "Exports metrics via OTLP gRPC."
      "opentelemetry_otlp_common opentelemetry_otlp_recordable opentelemetry_exporter_otlp_grpc_client"
    )

    opentelemetry_add_pkgconfig(
      exporter_otlp_grpc_metric_builder
      "OpenTelemetry OTLP - gRPC Metric Builder"
      "Builder for OTLP gRPC metric exporter."
      "opentelemetry_exporter_otlp_grpc_metrics opentelemetry_exporter_otlp_builder_utils opentelemetry_configuration_core"
    )
  endif()

endif()

if(OTELCPP_WITH_OTLP_HTTP)

  #
  # opentelemetry_exporter_otlp_http_client
  #

  add_library(
    opentelemetry_exporter_otlp_http_client
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_http.cc
    src/otlp_http_client.cc)
  set_target_properties(opentelemetry_exporter_otlp_http_client
                        PROPERTIES EXPORT_NAME otlp_http_client)
  set_target_version(opentelemetry_exporter_otlp_http_client)

  target_link_libraries(
    opentelemetry_exporter_otlp_http_client
    PUBLIC opentelemetry_ext "$<BUILD_INTERFACE:opentelemetry_proto>"
    PRIVATE "$<INSTALL_INTERFACE:opentelemetry_proto>")

  target_link_libraries(
    opentelemetry_exporter_otlp_http_client
    PUBLIC opentelemetry_http_client
    PRIVATE opentelemetry_common opentelemetry_exporter_otlp_json_converter)

  target_include_directories(
    opentelemetry_exporter_otlp_http_client
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
           "$<INSTALL_INTERFACE:include>")

  list(APPEND OPENTELEMETRY_OTLP_HTTP_TARGETS
       opentelemetry_exporter_otlp_http_client)

  #
  # opentelemetry_exporter_otlp_http
  #

  add_library(
    opentelemetry_exporter_otlp_http
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_http_exporter.cc
    src/otlp_http_exporter_factory.cc src/otlp_http_exporter_options.cc)

  set_target_properties(opentelemetry_exporter_otlp_http
                        PROPERTIES EXPORT_NAME otlp_http_exporter)
  set_target_version(opentelemetry_exporter_otlp_http)

  target_link_libraries(
    opentelemetry_exporter_otlp_http
    PUBLIC opentelemetry_otlp_common opentelemetry_otlp_recordable
           opentelemetry_exporter_otlp_http_client)

  list(APPEND OPENTELEMETRY_OTLP_HTTP_TARGETS opentelemetry_exporter_otlp_http)

  #
  # opentelemetry_exporter_otlp_http_builder
  #

  add_library(
    opentelemetry_exporter_otlp_http_builder
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_http_span_builder.cc)

  set_target_properties(opentelemetry_exporter_otlp_http_builder
                        PROPERTIES EXPORT_NAME otlp_http_exporter_builder)
  set_target_version(opentelemetry_exporter_otlp_http_builder)

  target_include_directories(
    opentelemetry_exporter_otlp_http_builder
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
           "$<INSTALL_INTERFACE:include>")

  target_link_libraries(
    opentelemetry_exporter_otlp_http_builder
    PUBLIC opentelemetry_configuration_core opentelemetry_trace
    PRIVATE opentelemetry_exporter_otlp_http
            opentelemetry_exporter_otlp_builder_utils)

  list(APPEND OPENTELEMETRY_OTLP_HTTP_BUILDER_TARGETS
       opentelemetry_exporter_otlp_http_builder)

  #
  # opentelemetry_exporter_otlp_http_log
  #

  add_library(
    opentelemetry_exporter_otlp_http_log
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_http_log_record_exporter.cc
    src/otlp_http_log_record_exporter_factory.cc
    src/otlp_http_log_record_exporter_options.cc)

  set_target_properties(opentelemetry_exporter_otlp_http_log
                        PROPERTIES EXPORT_NAME otlp_http_log_record_exporter)
  set_target_version(opentelemetry_exporter_otlp_http_log)

  target_link_libraries(
    opentelemetry_exporter_otlp_http_log
    PUBLIC opentelemetry_otlp_common opentelemetry_otlp_recordable
           opentelemetry_exporter_otlp_http_client)

  list(APPEND OPENTELEMETRY_OTLP_HTTP_TARGETS
       opentelemetry_exporter_otlp_http_log)

  #
  # opentelemetry_exporter_otlp_http_log_builder
  #

  add_library(
    opentelemetry_exporter_otlp_http_log_builder
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_http_log_record_builder.cc)

  set_target_properties(
    opentelemetry_exporter_otlp_http_log_builder
    PROPERTIES EXPORT_NAME otlp_http_log_record_exporter_builder)
  set_target_version(opentelemetry_exporter_otlp_http_log_builder)

  target_include_directories(
    opentelemetry_exporter_otlp_http_log_builder
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
           "$<INSTALL_INTERFACE:include>")

  target_link_libraries(
    opentelemetry_exporter_otlp_http_log_builder
    PUBLIC opentelemetry_configuration_core opentelemetry_logs
    PRIVATE opentelemetry_exporter_otlp_http_log
            opentelemetry_exporter_otlp_builder_utils)

  list(APPEND OPENTELEMETRY_OTLP_HTTP_BUILDER_TARGETS
       opentelemetry_exporter_otlp_http_log_builder)

  #
  # opentelemetry_exporter_otlp_http_metric
  #

  add_library(
    opentelemetry_exporter_otlp_http_metric
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_http_metric_exporter.cc
    src/otlp_http_metric_exporter_factory.cc
    src/otlp_http_metric_exporter_options.cc)

  set_target_properties(opentelemetry_exporter_otlp_http_metric
                        PROPERTIES EXPORT_NAME otlp_http_metric_exporter)
  set_target_version(opentelemetry_exporter_otlp_http_metric)

  target_link_libraries(
    opentelemetry_exporter_otlp_http_metric
    PUBLIC opentelemetry_otlp_common opentelemetry_otlp_recordable
           opentelemetry_exporter_otlp_http_client)

  list(APPEND OPENTELEMETRY_OTLP_HTTP_TARGETS
       opentelemetry_exporter_otlp_http_metric)

  #
  # opentelemetry_exporter_otlp_http_metric_builder
  #

  add_library(
    opentelemetry_exporter_otlp_http_metric_builder
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_http_push_metric_builder.cc)

  set_target_properties(
    opentelemetry_exporter_otlp_http_metric_builder
    PROPERTIES EXPORT_NAME otlp_http_metric_exporter_builder)
  set_target_version(opentelemetry_exporter_otlp_http_metric_builder)

  target_include_directories(
    opentelemetry_exporter_otlp_http_metric_builder
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
           "$<INSTALL_INTERFACE:include>")

  target_link_libraries(
    opentelemetry_exporter_otlp_http_metric_builder
    PUBLIC opentelemetry_configuration_core opentelemetry_metrics
    PRIVATE opentelemetry_exporter_otlp_http_metric
            opentelemetry_exporter_otlp_builder_utils)

  list(APPEND OPENTELEMETRY_OTLP_HTTP_BUILDER_TARGETS
       opentelemetry_exporter_otlp_http_metric_builder)

  if(OTELCPP_INSTALL)
    set(_otlp_http_client_pc_requires
        "opentelemetry_api opentelemetry_exporter_otlp_json_writer opentelemetry_exporter_otlp_json_converter"
    )
    if(OTELCPP_WITH_HTTP_CLIENT_CURL)
      string(APPEND _otlp_http_client_pc_requires
             " opentelemetry_http_client_curl")
    endif()
    opentelemetry_add_pkgconfig(
      exporter_otlp_http_client "OpenTelemetry OTLP - HTTP Client"
      "HTTP client for OTLP protocol." "${_otlp_http_client_pc_requires}")

    opentelemetry_add_pkgconfig(
      exporter_otlp_http
      "OpenTelemetry OTLP - HTTP Span Exporter"
      "Exports trace spans via OTLP HTTP."
      "opentelemetry_otlp_common opentelemetry_otlp_recordable opentelemetry_exporter_otlp_http_client"
    )

    opentelemetry_add_pkgconfig(
      exporter_otlp_http_builder
      "OpenTelemetry OTLP - HTTP Span Builder"
      "Builder for OTLP HTTP span exporter."
      "opentelemetry_exporter_otlp_http opentelemetry_exporter_otlp_builder_utils opentelemetry_configuration_core"
    )

    opentelemetry_add_pkgconfig(
      exporter_otlp_http_log
      "OpenTelemetry OTLP - HTTP Log Exporter"
      "Exports log records via OTLP HTTP."
      "opentelemetry_otlp_common opentelemetry_otlp_recordable opentelemetry_exporter_otlp_http_client"
    )

    opentelemetry_add_pkgconfig(
      exporter_otlp_http_log_builder
      "OpenTelemetry OTLP - HTTP Log Builder"
      "Builder for OTLP HTTP log record exporter."
      "opentelemetry_exporter_otlp_http_log opentelemetry_exporter_otlp_builder_utils opentelemetry_configuration_core"
    )

    opentelemetry_add_pkgconfig(
      exporter_otlp_http_metric
      "OpenTelemetry OTLP - HTTP Metric Exporter"
      "Exports metrics via OTLP HTTP."
      "opentelemetry_otlp_common opentelemetry_otlp_recordable opentelemetry_exporter_otlp_http_client"
    )

    opentelemetry_add_pkgconfig(
      exporter_otlp_http_metric_builder
      "OpenTelemetry OTLP - HTTP Metric Builder"
      "Builder for OTLP HTTP metric exporter."
      "opentelemetry_exporter_otlp_http_metric opentelemetry_exporter_otlp_builder_utils opentelemetry_configuration_core"
    )
  endif()

endif()

if(OTELCPP_WITH_OTLP_FILE)

  #
  # opentelemetry_exporter_otlp_file_client
  #

  add_library(opentelemetry_exporter_otlp_file_client
              ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_file_client.cc)
  set_target_properties(opentelemetry_exporter_otlp_file_client
                        PROPERTIES EXPORT_NAME otlp_file_client)
  set_target_version(opentelemetry_exporter_otlp_file_client)

  target_link_libraries(
    opentelemetry_exporter_otlp_file_client
    PUBLIC opentelemetry_sdk opentelemetry_common
           "$<BUILD_INTERFACE:opentelemetry_proto>"
    PRIVATE "$<INSTALL_INTERFACE:opentelemetry_proto>"
            opentelemetry_exporter_otlp_json_converter)

  target_include_directories(
    opentelemetry_exporter_otlp_file_client
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
           "$<INSTALL_INTERFACE:include>")

  list(APPEND OPENTELEMETRY_OTLP_FILE_TARGETS
       opentelemetry_exporter_otlp_file_client)

  #
  # opentelemetry_exporter_otlp_file
  #

  add_library(
    opentelemetry_exporter_otlp_file
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_file_exporter.cc
    src/otlp_file_exporter_factory.cc src/otlp_file_exporter_options.cc)

  set_target_properties(opentelemetry_exporter_otlp_file
                        PROPERTIES EXPORT_NAME otlp_file_exporter)
  set_target_version(opentelemetry_exporter_otlp_file)

  target_link_libraries(
    opentelemetry_exporter_otlp_file
    PUBLIC opentelemetry_otlp_common opentelemetry_otlp_recordable
           opentelemetry_exporter_otlp_file_client)

  list(APPEND OPENTELEMETRY_OTLP_FILE_TARGETS opentelemetry_exporter_otlp_file)

  #
  # opentelemetry_exporter_otlp_file_builder
  #

  add_library(
    opentelemetry_exporter_otlp_file_builder
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_file_span_builder.cc)

  set_target_properties(opentelemetry_exporter_otlp_file_builder
                        PROPERTIES EXPORT_NAME otlp_file_exporter_builder)
  set_target_version(opentelemetry_exporter_otlp_file_builder)

  target_include_directories(
    opentelemetry_exporter_otlp_file_builder
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
           "$<INSTALL_INTERFACE:include>")

  target_link_libraries(
    opentelemetry_exporter_otlp_file_builder
    PUBLIC opentelemetry_configuration_core opentelemetry_trace
    PRIVATE opentelemetry_exporter_otlp_file)

  list(APPEND OPENTELEMETRY_OTLP_FILE_BUILDER_TARGETS
       opentelemetry_exporter_otlp_file_builder)

  #
  # opentelemetry_exporter_otlp_file_log
  #

  add_library(
    opentelemetry_exporter_otlp_file_log
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_file_log_record_exporter.cc
    src/otlp_file_log_record_exporter_factory.cc
    src/otlp_file_log_record_exporter_options.cc)

  set_target_properties(opentelemetry_exporter_otlp_file_log
                        PROPERTIES EXPORT_NAME otlp_file_log_record_exporter)
  set_target_version(opentelemetry_exporter_otlp_file_log)

  target_link_libraries(
    opentelemetry_exporter_otlp_file_log
    PUBLIC opentelemetry_otlp_common opentelemetry_otlp_recordable
           opentelemetry_exporter_otlp_file_client)

  list(APPEND OPENTELEMETRY_OTLP_FILE_TARGETS
       opentelemetry_exporter_otlp_file_log)

  #
  # opentelemetry_exporter_otlp_file_log_builder
  #

  add_library(
    opentelemetry_exporter_otlp_file_log_builder
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_file_log_record_builder.cc)

  set_target_properties(
    opentelemetry_exporter_otlp_file_log_builder
    PROPERTIES EXPORT_NAME otlp_file_log_record_exporter_builder)
  set_target_version(opentelemetry_exporter_otlp_file_log_builder)

  target_include_directories(
    opentelemetry_exporter_otlp_file_log_builder
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
           "$<INSTALL_INTERFACE:include>")

  target_link_libraries(
    opentelemetry_exporter_otlp_file_log_builder
    PUBLIC opentelemetry_configuration_core opentelemetry_logs
    PRIVATE opentelemetry_exporter_otlp_file_log)

  list(APPEND OPENTELEMETRY_OTLP_FILE_BUILDER_TARGETS
       opentelemetry_exporter_otlp_file_log_builder)

  #
  # opentelemetry_exporter_otlp_file_metric
  #

  add_library(
    opentelemetry_exporter_otlp_file_metric
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_file_metric_exporter.cc
    src/otlp_file_metric_exporter_factory.cc
    src/otlp_file_metric_exporter_options.cc)

  set_target_properties(opentelemetry_exporter_otlp_file_metric
                        PROPERTIES EXPORT_NAME otlp_file_metric_exporter)
  set_target_version(opentelemetry_exporter_otlp_file_metric)

  target_link_libraries(
    opentelemetry_exporter_otlp_file_metric
    PUBLIC opentelemetry_otlp_common opentelemetry_otlp_recordable
           opentelemetry_exporter_otlp_file_client)

  list(APPEND OPENTELEMETRY_OTLP_FILE_TARGETS
       opentelemetry_exporter_otlp_file_metric)

  #
  # opentelemetry_exporter_otlp_file_metric_builder
  #

  add_library(
    opentelemetry_exporter_otlp_file_metric_builder
    ${OPENTELEMETRY_OTLP_TARGETS_LIB_TYPE} src/otlp_file_push_metric_builder.cc)

  set_target_properties(
    opentelemetry_exporter_otlp_file_metric_builder
    PROPERTIES EXPORT_NAME otlp_file_metric_exporter_builder)
  set_target_version(opentelemetry_exporter_otlp_file_metric_builder)

  target_include_directories(
    opentelemetry_exporter_otlp_file_metric_builder
    PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
           "$<INSTALL_INTERFACE:include>")

  target_link_libraries(
    opentelemetry_exporter_otlp_file_metric_builder
    PUBLIC opentelemetry_configuration_core opentelemetry_metrics
    PRIVATE opentelemetry_exporter_otlp_file_metric
            opentelemetry_exporter_otlp_builder_utils)

  list(APPEND OPENTELEMETRY_OTLP_FILE_BUILDER_TARGETS
       opentelemetry_exporter_otlp_file_metric_builder)

  if(OTELCPP_INSTALL)
    opentelemetry_add_pkgconfig(
      exporter_otlp_file_client
      "OpenTelemetry OTLP - File Client"
      "File client for OTLP protocol."
      "opentelemetry_api opentelemetry_common opentelemetry_exporter_otlp_json_writer opentelemetry_exporter_otlp_json_converter"
    )

    opentelemetry_add_pkgconfig(
      exporter_otlp_file
      "OpenTelemetry OTLP - File Span Exporter"
      "Exports trace spans to file via OTLP."
      "opentelemetry_otlp_common opentelemetry_otlp_recordable opentelemetry_exporter_otlp_file_client"
    )

    opentelemetry_add_pkgconfig(
      exporter_otlp_file_builder "OpenTelemetry OTLP - File Span Builder"
      "Builder for OTLP file span exporter."
      "opentelemetry_exporter_otlp_file opentelemetry_configuration_core")

    opentelemetry_add_pkgconfig(
      exporter_otlp_file_log
      "OpenTelemetry OTLP - File Log Exporter"
      "Exports log records to file via OTLP."
      "opentelemetry_otlp_common opentelemetry_otlp_recordable opentelemetry_exporter_otlp_file_client"
    )

    opentelemetry_add_pkgconfig(
      exporter_otlp_file_log_builder "OpenTelemetry OTLP - File Log Builder"
      "Builder for OTLP file log record exporter."
      "opentelemetry_exporter_otlp_file_log opentelemetry_configuration_core")

    opentelemetry_add_pkgconfig(
      exporter_otlp_file_metric
      "OpenTelemetry OTLP - File Metric Exporter"
      "Exports metrics to file via OTLP."
      "opentelemetry_otlp_common opentelemetry_otlp_recordable opentelemetry_exporter_otlp_file_client"
    )

    opentelemetry_add_pkgconfig(
      exporter_otlp_file_metric_builder
      "OpenTelemetry OTLP - File Metric Builder"
      "Builder for OTLP file metric exporter."
      "opentelemetry_exporter_otlp_file_metric opentelemetry_exporter_otlp_builder_utils opentelemetry_configuration_core"
    )
  endif()

endif()

target_link_libraries(
  opentelemetry_otlp_recordable
  PUBLIC opentelemetry_trace opentelemetry_resources opentelemetry_proto)

otel_add_component(
  COMPONENT
  exporters_otlp_common
  DEPRECATED_NAMES
  exporters_otlp_builder_utils
  TARGETS
  opentelemetry_otlp_common
  opentelemetry_otlp_recordable
  opentelemetry_proto
  opentelemetry_exporter_otlp_builder_utils
  opentelemetry_exporter_otlp_json_converter
  ${OPENTELEMETRY_OTLP_JSON_WRITER_TARGETS}
  FILES_DIRECTORY
  "include/opentelemetry/exporters/otlp"
  FILES_DESTINATION
  "include/opentelemetry/exporters"
  FILES_MATCHING
  PATTERN
  "*.h"
  PATTERN
  "otlp_http*.h"
  EXCLUDE
  PATTERN
  "otlp_grpc*.h"
  EXCLUDE
  PATTERN
  "otlp_file*.h"
  EXCLUDE)

if(OTELCPP_WITH_OTLP_GRPC)
  otel_add_component(
    COMPONENT
    exporters_otlp_grpc
    DEPRECATED_NAMES
    exporters_otlp_grpc_builder
    TARGETS
    ${OPENTELEMETRY_OTLP_GRPC_TARGETS}
    ${OPENTELEMETRY_OTLP_GRPC_BUILDER_TARGETS}
    FILES_DIRECTORY
    "include/opentelemetry/exporters/otlp"
    FILES_DESTINATION
    "include/opentelemetry/exporters"
    FILES_MATCHING
    PATTERN
    "otlp_grpc*.h")

endif()

if(OTELCPP_WITH_OTLP_HTTP)
  otel_add_component(
    COMPONENT
    exporters_otlp_http
    DEPRECATED_NAMES
    exporters_otlp_http_builder
    TARGETS
    ${OPENTELEMETRY_OTLP_HTTP_TARGETS}
    ${OPENTELEMETRY_OTLP_HTTP_BUILDER_TARGETS}
    FILES_DIRECTORY
    "include/opentelemetry/exporters/otlp"
    FILES_DESTINATION
    "include/opentelemetry/exporters"
    FILES_MATCHING
    PATTERN
    "otlp_http*.h")

endif()

if(OTELCPP_WITH_OTLP_FILE)
  otel_add_component(
    COMPONENT
    exporters_otlp_file
    DEPRECATED_NAMES
    exporters_otlp_file_builder
    TARGETS
    ${OPENTELEMETRY_OTLP_FILE_TARGETS}
    ${OPENTELEMETRY_OTLP_FILE_BUILDER_TARGETS}
    FILES_DIRECTORY
    "include/opentelemetry/exporters/otlp"
    FILES_DESTINATION
    "include/opentelemetry/exporters"
    FILES_MATCHING
    PATTERN
    "otlp_file*.h")

endif()

if(OTELCPP_BUILD_TESTING)
  add_executable(otlp_recordable_test test/otlp_recordable_test.cc)
  target_link_libraries(
    otlp_recordable_test ${GTEST_BOTH_LIBRARIES} ${CMAKE_THREAD_LIBS_INIT}
    opentelemetry_otlp_recordable protobuf::libprotobuf)
  gtest_add_tests(
    TARGET otlp_recordable_test
    TEST_PREFIX exporter.otlp.
    TEST_LIST otlp_recordable_test)

  add_executable(otlp_log_recordable_test test/otlp_log_recordable_test.cc)
  target_link_libraries(otlp_log_recordable_test ${GTEST_BOTH_LIBRARIES}
                        ${CMAKE_THREAD_LIBS_INIT} opentelemetry_otlp_recordable)
  if(OTELCPP_WITH_OTLP_UTF8_VALIDITY AND TARGET utf8_range::utf8_validity)
    target_compile_definitions(otlp_log_recordable_test
                               PRIVATE ENABLE_OTLP_UTF8_VALIDITY)
  endif()
  gtest_add_tests(
    TARGET otlp_log_recordable_test
    TEST_PREFIX exporter.otlp.
    TEST_LIST otlp_log_recordable_test)

  add_executable(otlp_populate_attribute_utils_test
                 test/otlp_populate_attribute_utils_test.cc)
  target_link_libraries(
    otlp_populate_attribute_utils_test ${GTEST_BOTH_LIBRARIES}
    ${CMAKE_THREAD_LIBS_INIT} opentelemetry_otlp_recordable)
  if(WITH_OTLP_UTF8_VALIDITY AND TARGET utf8_range::utf8_validity)
    target_compile_definitions(otlp_populate_attribute_utils_test
                               PRIVATE ENABLE_OTLP_UTF8_VALIDITY)
  endif()
  gtest_add_tests(
    TARGET otlp_populate_attribute_utils_test
    TEST_PREFIX exporter.otlp.
    TEST_LIST otlp_populate_attribute_utils_test)

  add_executable(otlp_metrics_serialization_test
                 test/otlp_metrics_serialization_test.cc)
  target_link_libraries(
    otlp_metrics_serialization_test ${GTEST_BOTH_LIBRARIES}
    ${CMAKE_THREAD_LIBS_INIT} opentelemetry_otlp_recordable
    protobuf::libprotobuf)
  gtest_add_tests(
    TARGET otlp_metrics_serialization_test
    TEST_PREFIX exporter.otlp.
    TEST_LIST otlp_metrics_serialization_test)

  add_executable(otlp_json_converter_test test/otlp_json_converter_test.cc)
  target_link_libraries(
    otlp_json_converter_test ${GTEST_BOTH_LIBRARIES} ${CMAKE_THREAD_LIBS_INIT}
    opentelemetry_exporter_otlp_json_converter protobuf::libprotobuf)
  gtest_add_tests(
    TARGET otlp_json_converter_test
    TEST_PREFIX exporter.otlp.
    TEST_LIST otlp_json_converter_test)

  if(OTELCPP_WITH_JSON_WRITER_NLOHMANN)
    add_executable(
      otlp_json_writer_nlohmann_test test/otlp_json_writer_nlohmann_test.cc
                                     test/otlp_json_writer_contract_test.cc)
    target_link_libraries(
      otlp_json_writer_nlohmann_test ${GTEST_BOTH_LIBRARIES}
      ${CMAKE_THREAD_LIBS_INIT} opentelemetry_exporter_otlp_json_writer
      opentelemetry_test_common)
    gtest_add_tests(
      TARGET otlp_json_writer_nlohmann_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_json_writer_nlohmann_test)
  endif()

  if(OTELCPP_WITH_OTLP_GRPC)
    add_executable(otlp_grpc_exporter_test test/otlp_grpc_exporter_test.cc)
    target_link_libraries(
      otlp_grpc_exporter_test ${GTEST_BOTH_LIBRARIES} ${CMAKE_THREAD_LIBS_INIT}
      ${GMOCK_LIB} opentelemetry_exporter_otlp_grpc opentelemetry_test_common)
    gtest_add_tests(
      TARGET otlp_grpc_exporter_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_grpc_exporter_test)

    add_executable(otlp_grpc_target_test test/otlp_grpc_target_test.cc)
    target_link_libraries(
      otlp_grpc_target_test ${GTEST_BOTH_LIBRARIES} ${CMAKE_THREAD_LIBS_INIT}
      ${GMOCK_LIB} opentelemetry_exporter_otlp_grpc)
    gtest_add_tests(
      TARGET otlp_grpc_target_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_grpc_target_test)

    add_executable(otlp_grpc_exporter_factory_test
                   test/otlp_grpc_exporter_factory_test.cc)
    target_link_libraries(
      otlp_grpc_exporter_factory_test ${GTEST_BOTH_LIBRARIES}
      ${CMAKE_THREAD_LIBS_INIT} ${GMOCK_LIB} opentelemetry_exporter_otlp_grpc)
    gtest_add_tests(
      TARGET otlp_grpc_exporter_factory_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_grpc_exporter_factory_test)

    add_executable(otlp_grpc_log_record_exporter_test
                   test/otlp_grpc_log_record_exporter_test.cc)
    target_link_libraries(
      otlp_grpc_log_record_exporter_test
      ${GTEST_BOTH_LIBRARIES}
      ${CMAKE_THREAD_LIBS_INIT}
      ${GMOCK_LIB}
      opentelemetry_exporter_otlp_grpc
      opentelemetry_exporter_otlp_grpc_log
      opentelemetry_trace
      opentelemetry_logs
      opentelemetry_test_common)
    gtest_add_tests(
      TARGET otlp_grpc_log_record_exporter_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_grpc_log_record_exporter_test)

    add_executable(otlp_grpc_log_record_exporter_factory_test
                   test/otlp_grpc_log_record_exporter_factory_test.cc)
    target_link_libraries(
      otlp_grpc_log_record_exporter_factory_test ${GTEST_BOTH_LIBRARIES}
      ${CMAKE_THREAD_LIBS_INIT} ${GMOCK_LIB}
      opentelemetry_exporter_otlp_grpc_log opentelemetry_logs)
    gtest_add_tests(
      TARGET otlp_grpc_log_record_exporter_factory_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_grpc_log_record_exporter_factory_test)

    add_executable(otlp_grpc_metric_exporter_test
                   test/otlp_grpc_metric_exporter_test.cc)
    target_link_libraries(
      otlp_grpc_metric_exporter_test
      ${GTEST_BOTH_LIBRARIES}
      ${CMAKE_THREAD_LIBS_INIT}
      ${GMOCK_LIB}
      opentelemetry_exporter_otlp_grpc
      opentelemetry_exporter_otlp_grpc_metrics
      opentelemetry_test_common)
    gtest_add_tests(
      TARGET otlp_grpc_metric_exporter_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_grpc_metric_exporter_test)

    add_executable(otlp_grpc_metric_exporter_factory_test
                   test/otlp_grpc_metric_exporter_factory_test.cc)
    target_link_libraries(
      otlp_grpc_metric_exporter_factory_test ${GTEST_BOTH_LIBRARIES}
      ${CMAKE_THREAD_LIBS_INIT} ${GMOCK_LIB}
      opentelemetry_exporter_otlp_grpc_metrics opentelemetry_metrics)
    gtest_add_tests(
      TARGET otlp_grpc_metric_exporter_factory_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_grpc_metric_exporter_factory_test)
  endif()

  if(OTELCPP_WITH_OTLP_HTTP)
    if(OTELCPP_WITH_JSON_WRITER_NLOHMANN)
      add_executable(otlp_http_exporter_test test/otlp_http_exporter_test.cc)
      target_link_libraries(
        otlp_http_exporter_test
        ${GTEST_BOTH_LIBRARIES}
        ${CMAKE_THREAD_LIBS_INIT}
        ${GMOCK_LIB}
        opentelemetry_exporter_otlp_http
        opentelemetry_http_client_nosend
        nlohmann_json::nlohmann_json
        protobuf::libprotobuf
        opentelemetry_test_common)
      if(WIN32)
        target_link_libraries(otlp_http_exporter_test ws2_32)
      endif()
      gtest_add_tests(
        TARGET otlp_http_exporter_test
        TEST_PREFIX exporter.otlp.
        TEST_LIST otlp_http_exporter_test)
    endif()

    add_executable(otlp_http_exporter_factory_test
                   test/otlp_http_exporter_factory_test.cc)
    target_link_libraries(
      otlp_http_exporter_factory_test ${GTEST_BOTH_LIBRARIES}
      ${CMAKE_THREAD_LIBS_INIT} ${GMOCK_LIB} opentelemetry_exporter_otlp_http)
    gtest_add_tests(
      TARGET otlp_http_exporter_factory_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_http_exporter_factory_test)

    if(OTELCPP_WITH_JSON_WRITER_NLOHMANN)
      add_executable(otlp_http_log_record_exporter_test
                     test/otlp_http_log_record_exporter_test.cc)
      target_link_libraries(
        otlp_http_log_record_exporter_test
        ${GTEST_BOTH_LIBRARIES}
        ${CMAKE_THREAD_LIBS_INIT}
        ${GMOCK_LIB}
        opentelemetry_exporter_otlp_http_log
        opentelemetry_logs
        opentelemetry_http_client_nosend
        nlohmann_json::nlohmann_json
        opentelemetry_test_common)
      if(WIN32)
        target_link_libraries(otlp_http_log_record_exporter_test ws2_32)
      endif()
      gtest_add_tests(
        TARGET otlp_http_log_record_exporter_test
        TEST_PREFIX exporter.otlp.
        TEST_LIST otlp_http_log_record_exporter_test)
    endif()

    add_executable(otlp_http_log_record_exporter_factory_test
                   test/otlp_http_log_record_exporter_factory_test.cc)
    target_link_libraries(
      otlp_http_log_record_exporter_factory_test ${GTEST_BOTH_LIBRARIES}
      ${CMAKE_THREAD_LIBS_INIT} ${GMOCK_LIB}
      opentelemetry_exporter_otlp_http_log opentelemetry_logs)
    gtest_add_tests(
      TARGET otlp_http_log_record_exporter_factory_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_http_log_record_exporter_factory_test)

    if(OTELCPP_WITH_JSON_WRITER_NLOHMANN)
      add_executable(otlp_http_metric_exporter_test
                     test/otlp_http_metric_exporter_test.cc)
      target_link_libraries(
        otlp_http_metric_exporter_test
        ${GTEST_BOTH_LIBRARIES}
        ${CMAKE_THREAD_LIBS_INIT}
        ${GMOCK_LIB}
        opentelemetry_exporter_otlp_http_metric
        opentelemetry_metrics
        opentelemetry_http_client_nosend
        nlohmann_json::nlohmann_json
        protobuf::libprotobuf
        opentelemetry_test_common)
      gtest_add_tests(
        TARGET otlp_http_metric_exporter_test
        TEST_PREFIX exporter.otlp.
        TEST_LIST otlp_http_metric_exporter_test)
    endif()

    add_executable(otlp_http_metric_exporter_factory_test
                   test/otlp_http_metric_exporter_factory_test.cc)
    target_link_libraries(
      otlp_http_metric_exporter_factory_test ${GTEST_BOTH_LIBRARIES}
      ${CMAKE_THREAD_LIBS_INIT} ${GMOCK_LIB}
      opentelemetry_exporter_otlp_http_metric opentelemetry_metrics)
    gtest_add_tests(
      TARGET otlp_http_metric_exporter_factory_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_http_metric_exporter_factory_test)

    add_executable(otlp_http_exporter_custom_client_test
                   test/otlp_http_exporter_custom_client_test.cc)
    target_link_libraries(
      otlp_http_exporter_custom_client_test ${GTEST_BOTH_LIBRARIES}
      ${CMAKE_THREAD_LIBS_INIT} ${GMOCK_LIB} opentelemetry_exporter_otlp_http
      opentelemetry_http_client_nosend)
    gtest_add_tests(
      TARGET otlp_http_exporter_custom_client_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_http_exporter_custom_client_test)

    add_executable(otlp_http_metric_exporter_custom_client_test
                   test/otlp_http_metric_exporter_custom_client_test.cc)
    target_link_libraries(
      otlp_http_metric_exporter_custom_client_test ${GTEST_BOTH_LIBRARIES}
      ${CMAKE_THREAD_LIBS_INIT} opentelemetry_exporter_otlp_http_metric
      opentelemetry_metrics opentelemetry_http_client_nosend)
    gtest_add_tests(
      TARGET otlp_http_metric_exporter_custom_client_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_http_metric_exporter_custom_client_test)

    add_executable(otlp_http_log_record_exporter_custom_client_test
                   test/otlp_http_log_record_exporter_custom_client_test.cc)
    target_link_libraries(
      otlp_http_log_record_exporter_custom_client_test ${GTEST_BOTH_LIBRARIES}
      ${CMAKE_THREAD_LIBS_INIT} opentelemetry_exporter_otlp_http_log
      opentelemetry_logs opentelemetry_http_client_nosend)
    gtest_add_tests(
      TARGET otlp_http_log_record_exporter_custom_client_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_http_log_record_exporter_custom_client_test)

    if(OTELCPP_WITH_JSON_WRITER_NLOHMANN)
      add_executable(otlp_http_exporter_custom_json_writer_test
                     test/otlp_http_exporter_custom_json_writer_test.cc)
      target_link_libraries(
        otlp_http_exporter_custom_json_writer_test
        ${GTEST_BOTH_LIBRARIES}
        ${CMAKE_THREAD_LIBS_INIT}
        ${GMOCK_LIB}
        opentelemetry_exporter_otlp_http
        opentelemetry_http_client_nosend
        opentelemetry_exporter_otlp_json_writer)
      gtest_add_tests(
        TARGET otlp_http_exporter_custom_json_writer_test
        TEST_PREFIX exporter.otlp.
        TEST_LIST otlp_http_exporter_custom_json_writer_test)

      add_executable(otlp_http_metric_exporter_custom_json_writer_test
                     test/otlp_http_metric_exporter_custom_json_writer_test.cc)
      target_link_libraries(
        otlp_http_metric_exporter_custom_json_writer_test
        ${GTEST_BOTH_LIBRARIES}
        ${CMAKE_THREAD_LIBS_INIT}
        opentelemetry_exporter_otlp_http_metric
        opentelemetry_metrics
        opentelemetry_http_client_nosend
        opentelemetry_exporter_otlp_json_writer)
      gtest_add_tests(
        TARGET otlp_http_metric_exporter_custom_json_writer_test
        TEST_PREFIX exporter.otlp.
        TEST_LIST otlp_http_metric_exporter_custom_json_writer_test)

      add_executable(
        otlp_http_log_record_exporter_custom_json_writer_test
        test/otlp_http_log_record_exporter_custom_json_writer_test.cc)
      target_link_libraries(
        otlp_http_log_record_exporter_custom_json_writer_test
        ${GTEST_BOTH_LIBRARIES}
        ${CMAKE_THREAD_LIBS_INIT}
        opentelemetry_exporter_otlp_http_log
        opentelemetry_logs
        opentelemetry_http_client_nosend
        opentelemetry_exporter_otlp_json_writer)
      gtest_add_tests(
        TARGET otlp_http_log_record_exporter_custom_json_writer_test
        TEST_PREFIX exporter.otlp.
        TEST_LIST otlp_http_log_record_exporter_custom_json_writer_test)
    endif()
  endif()

  if(OTELCPP_WITH_OTLP_FILE)
    if(OTELCPP_WITH_JSON_WRITER_NLOHMANN)
      add_executable(otlp_file_client_test test/otlp_file_client_test.cc)
      target_link_libraries(
        otlp_file_client_test
        ${GTEST_BOTH_LIBRARIES}
        ${CMAKE_THREAD_LIBS_INIT}
        ${GMOCK_LIB}
        opentelemetry_exporter_otlp_file
        opentelemetry_otlp_recordable
        opentelemetry_exporter_otlp_json_writer
        nlohmann_json::nlohmann_json)
      gtest_add_tests(
        TARGET otlp_file_client_test
        TEST_PREFIX exporter.otlp.
        TEST_LIST otlp_file_client_test)
    endif()

    if(OTELCPP_WITH_JSON_WRITER_NLOHMANN)
      add_executable(otlp_file_exporter_test test/otlp_file_exporter_test.cc)
      target_link_libraries(
        otlp_file_exporter_test
        ${GTEST_BOTH_LIBRARIES}
        ${CMAKE_THREAD_LIBS_INIT}
        ${GMOCK_LIB}
        opentelemetry_exporter_otlp_file
        nlohmann_json::nlohmann_json
        protobuf::libprotobuf)
      gtest_add_tests(
        TARGET otlp_file_exporter_test
        TEST_PREFIX exporter.otlp.
        TEST_LIST otlp_file_exporter_test)
    endif()

    add_executable(otlp_file_exporter_factory_test
                   test/otlp_file_exporter_factory_test.cc)
    target_link_libraries(
      otlp_file_exporter_factory_test ${GTEST_BOTH_LIBRARIES}
      ${CMAKE_THREAD_LIBS_INIT} ${GMOCK_LIB} opentelemetry_exporter_otlp_file)
    gtest_add_tests(
      TARGET otlp_file_exporter_factory_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_file_exporter_factory_test)

    if(OTELCPP_WITH_JSON_WRITER_NLOHMANN)
      add_executable(otlp_file_log_record_exporter_test
                     test/otlp_file_log_record_exporter_test.cc)
      target_link_libraries(
        otlp_file_log_record_exporter_test
        ${GTEST_BOTH_LIBRARIES}
        ${CMAKE_THREAD_LIBS_INIT}
        ${GMOCK_LIB}
        opentelemetry_exporter_otlp_file_log
        opentelemetry_logs
        nlohmann_json::nlohmann_json)
      gtest_add_tests(
        TARGET otlp_file_log_record_exporter_test
        TEST_PREFIX exporter.otlp.
        TEST_LIST otlp_file_log_record_exporter_test)
    endif()

    add_executable(otlp_file_log_record_exporter_factory_test
                   test/otlp_file_log_record_exporter_factory_test.cc)
    target_link_libraries(
      otlp_file_log_record_exporter_factory_test ${GTEST_BOTH_LIBRARIES}
      ${CMAKE_THREAD_LIBS_INIT} ${GMOCK_LIB}
      opentelemetry_exporter_otlp_file_log opentelemetry_logs)
    gtest_add_tests(
      TARGET otlp_file_log_record_exporter_factory_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_file_log_record_exporter_factory_test)

    if(OTELCPP_WITH_JSON_WRITER_NLOHMANN)
      add_executable(otlp_file_metric_exporter_test
                     test/otlp_file_metric_exporter_test.cc)
      target_link_libraries(
        otlp_file_metric_exporter_test
        ${GTEST_BOTH_LIBRARIES}
        ${CMAKE_THREAD_LIBS_INIT}
        ${GMOCK_LIB}
        opentelemetry_exporter_otlp_file_metric
        opentelemetry_metrics
        nlohmann_json::nlohmann_json
        protobuf::libprotobuf)
      gtest_add_tests(
        TARGET otlp_file_metric_exporter_test
        TEST_PREFIX exporter.otlp.
        TEST_LIST otlp_file_metric_exporter_test)
    endif()

    add_executable(otlp_file_metric_exporter_factory_test
                   test/otlp_file_metric_exporter_factory_test.cc)
    target_link_libraries(
      otlp_file_metric_exporter_factory_test ${GTEST_BOTH_LIBRARIES}
      ${CMAKE_THREAD_LIBS_INIT} ${GMOCK_LIB}
      opentelemetry_exporter_otlp_file_metric opentelemetry_metrics)
    gtest_add_tests(
      TARGET otlp_file_metric_exporter_factory_test
      TEST_PREFIX exporter.otlp.
      TEST_LIST otlp_file_metric_exporter_factory_test)

    if(OTELCPP_WITH_JSON_WRITER_NLOHMANN)
      add_executable(otlp_file_exporter_default_json_writer_test
                     test/otlp_file_exporter_default_json_writer_test.cc)
      target_link_libraries(
        otlp_file_exporter_default_json_writer_test ${GTEST_BOTH_LIBRARIES}
        ${CMAKE_THREAD_LIBS_INIT} ${GMOCK_LIB} opentelemetry_exporter_otlp_file)
      gtest_add_tests(
        TARGET otlp_file_exporter_default_json_writer_test
        TEST_PREFIX exporter.otlp.
        TEST_LIST otlp_file_exporter_default_json_writer_test)

      add_executable(
        otlp_file_log_record_exporter_default_json_writer_test
        test/otlp_file_log_record_exporter_default_json_writer_test.cc)
      target_link_libraries(
        otlp_file_log_record_exporter_default_json_writer_test
        ${GTEST_BOTH_LIBRARIES} ${CMAKE_THREAD_LIBS_INIT} ${GMOCK_LIB}
        opentelemetry_exporter_otlp_file_log opentelemetry_logs)
      gtest_add_tests(
        TARGET otlp_file_log_record_exporter_default_json_writer_test
        TEST_PREFIX exporter.otlp.
        TEST_LIST otlp_file_log_record_exporter_default_json_writer_test)

      add_executable(otlp_file_metric_exporter_default_json_writer_test
                     test/otlp_file_metric_exporter_default_json_writer_test.cc)
      target_link_libraries(
        otlp_file_metric_exporter_default_json_writer_test
        ${GTEST_BOTH_LIBRARIES} ${CMAKE_THREAD_LIBS_INIT} ${GMOCK_LIB}
        opentelemetry_exporter_otlp_file_metric opentelemetry_metrics)
      gtest_add_tests(
        TARGET otlp_file_metric_exporter_default_json_writer_test
        TEST_PREFIX exporter.otlp.
        TEST_LIST otlp_file_metric_exporter_default_json_writer_test)
    endif()
  endif()
endif() # OTELCPP_BUILD_TESTING

if(OTELCPP_BUILD_TESTING
   AND OTELCPP_WITH_BENCHMARK
   AND OTELCPP_WITH_OTLP_HTTP)
  add_executable(otlp_http_metric_exporter_benchmark
                 benchmark/otlp_http_metric_exporter_benchmark.cc)

  target_link_libraries(
    otlp_http_metric_exporter_benchmark
    PRIVATE opentelemetry_exporter_otlp_http_metric opentelemetry_metrics
            opentelemetry_resources benchmark::benchmark
            ${CMAKE_THREAD_LIBS_INIT})
endif()

if(OTELCPP_BUILD_TESTING
   AND OTELCPP_WITH_BENCHMARK
   AND OTELCPP_WITH_OTLP_FILE
   AND OTELCPP_WITH_JSON_WRITER_NLOHMANN)
  add_executable(otlp_file_client_json_benchmark
                 benchmark/otlp_file_client_json_benchmark.cc)

  target_link_libraries(
    otlp_file_client_json_benchmark
    PRIVATE opentelemetry_exporter_otlp_file_client benchmark::benchmark
            ${CMAKE_THREAD_LIBS_INIT})
endif()

if(OTELCPP_BUILD_TESTING AND OTELCPP_WITH_BENCHMARK)
  add_executable(otlp_recordable_benchmark test/otlp_recordable_benchmark.cc)

  target_link_libraries(
    otlp_recordable_benchmark
    PRIVATE opentelemetry_otlp_recordable
            opentelemetry_trace
            opentelemetry_metrics
            opentelemetry_resources
            benchmark::benchmark
            opentelemetry_test_common
            ${CMAKE_THREAD_LIBS_INIT})
endif()
