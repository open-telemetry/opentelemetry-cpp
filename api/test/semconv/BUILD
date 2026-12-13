# Copyright The OpenTelemetry Authors
# SPDX-License-Identifier: Apache-2.0

load("@rules_cc//cc:cc_test.bzl", "cc_test")
load(":semconv_headers_test.bzl", "semconv_headers_test_src")

semconv_headers_test_src(
    name = "semconv_stable_headers_test_src",
    out = "semconv_stable_headers_test.cc",
    headers = ["//api:semconv_stable_headers"],
    test_name = "StableHeadersCompile",
)

cc_test(
    name = "semconv_stable_headers_test",
    srcs = [":semconv_stable_headers_test.cc"],
    tags = [
        "api",
        "semconv",
        "test",
    ],
    deps = [
        "//api",
        "@com_google_googletest//:gtest_main",
    ],
)

semconv_headers_test_src(
    name = "semconv_incubating_headers_test_src",
    out = "semconv_incubating_headers_test.cc",
    headers = ["//api:semconv_incubating_headers"],
    test_name = "IncubatingHeadersCompile",
)

cc_test(
    name = "semconv_incubating_headers_test",
    srcs = [":semconv_incubating_headers_test.cc"],
    tags = [
        "api",
        "semconv",
        "test",
    ],
    deps = [
        "//api",
        "@com_google_googletest//:gtest_main",
    ],
)
