# Copyright The OpenTelemetry Authors
# SPDX-License-Identifier: Apache-2.0

def _semconv_headers_test_src_impl(ctx):
    headers = []
    prefix = "api/include/"
    for f in ctx.files.headers:
        idx = f.short_path.find(prefix)
        if idx < 0:
            fail("Unexpected semconv header path: " + f.short_path)
        headers.append(f.short_path[idx + len(prefix):])
    if not headers:
        fail("No semconv headers found for " + ctx.attr.name)
    headers = sorted(headers)
    lines = [
        "// Copyright The OpenTelemetry Authors",
        "// SPDX-License-Identifier: Apache-2.0",
        "",
        "#include <gtest/gtest.h>",
        "#include <string>",
        "",
        "// Generated *_metrics.h headers include only meter.h, which forward-declares",
        "// instrument types. Include complete instrument definitions before the semconv",
        "// headers, using IWYU pragma: keep for these compile-only test includes.",
        '#include "opentelemetry/metrics/async_instruments.h"  // IWYU pragma: keep',
        '#include "opentelemetry/metrics/sync_instruments.h"   // IWYU pragma: keep',
        "",
    ]
    for h in headers:
        if h.rsplit("/", 1)[-1].startswith("linux_"):
            # namespace linux collides with the predefined GNU macro `linux` under -std=gnu++*.
            lines.extend([
                "#ifndef linux",
                '#  include "{}"  // IWYU pragma: keep'.format(h),
                "#endif",
            ])
        else:
            lines.append('#include "{}"  // IWYU pragma: keep'.format(h))
    lines.extend([
        "",
        "TEST(SemconvHeadersTest, {})".format(ctx.attr.test_name),
        "{",
        "  SUCCEED();",
        "}",
        "",
    ])
    ctx.actions.write(output = ctx.outputs.out, content = "\n".join(lines))
    return [DefaultInfo(files = depset([ctx.outputs.out]))]

semconv_headers_test_src = rule(
    implementation = _semconv_headers_test_src_impl,
    attrs = {
        "headers": attr.label_list(allow_files = [".h"], mandatory = True),
        "test_name": attr.string(mandatory = True),
        "out": attr.output(mandatory = True),
    },
)
