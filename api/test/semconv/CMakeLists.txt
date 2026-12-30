# Copyright The OpenTelemetry Authors
# SPDX-License-Identifier: Apache-2.0

include(GoogleTest)

get_filename_component(SEMCONV_INCLUDE_DIR
                       "${CMAKE_CURRENT_SOURCE_DIR}/../../include" ABSOLUTE)

file(
  GLOB SEMCONV_STABLE_HEADERS CONFIGURE_DEPENDS
  RELATIVE "${SEMCONV_INCLUDE_DIR}"
  "${SEMCONV_INCLUDE_DIR}/opentelemetry/semconv/*.h")
list(SORT SEMCONV_STABLE_HEADERS)
if(NOT SEMCONV_STABLE_HEADERS)
  message(
    FATAL_ERROR
      "No stable semconv headers found in ${SEMCONV_INCLUDE_DIR}/opentelemetry/semconv"
  )
endif()

file(
  GLOB SEMCONV_INCUBATING_HEADERS CONFIGURE_DEPENDS
  RELATIVE "${SEMCONV_INCLUDE_DIR}"
  "${SEMCONV_INCLUDE_DIR}/opentelemetry/semconv/incubating/*.h")
list(SORT SEMCONV_INCUBATING_HEADERS)
if(NOT SEMCONV_INCUBATING_HEADERS)
  message(
    FATAL_ERROR
      "No incubating semconv headers found in ${SEMCONV_INCLUDE_DIR}/opentelemetry/semconv/incubating"
  )
endif()

function(add_semconv_headers_test target_name test_name headers_var)
  set(SEMCONV_HEADER_INCLUDES "")
  foreach(header IN LISTS ${headers_var})
    if(header MATCHES "/linux_[^/]+\\.h$")
      # namespace linux collides with the predefined GNU macro `linux` under
      # -std=gnu++*.
      string(
        APPEND
        SEMCONV_HEADER_INCLUDES
        "#ifndef linux\n#  include \"${header}\"  // IWYU pragma: keep\n#endif\n"
      )
    else()
      string(APPEND SEMCONV_HEADER_INCLUDES
             "#include \"${header}\"  // IWYU pragma: keep\n")
    endif()
  endforeach()
  set(SEMCONV_TEST_NAME "${test_name}")
  set(test_src "${CMAKE_CURRENT_BINARY_DIR}/${target_name}.cc")
  configure_file("${CMAKE_CURRENT_SOURCE_DIR}/semconv_headers_test.cc.in"
                 "${test_src}" @ONLY)

  add_executable(${target_name} "${test_src}")
  target_link_libraries(${target_name} ${GTEST_BOTH_LIBRARIES}
                        ${CMAKE_THREAD_LIBS_INIT} opentelemetry_api)
  gtest_add_tests(
    TARGET ${target_name}
    TEST_PREFIX semconv.
    TEST_LIST ${target_name})
endfunction()

add_semconv_headers_test(semconv_stable_headers_test StableHeadersCompile
                         SEMCONV_STABLE_HEADERS)
add_semconv_headers_test(semconv_incubating_headers_test
                         IncubatingHeadersCompile SEMCONV_INCUBATING_HEADERS)
