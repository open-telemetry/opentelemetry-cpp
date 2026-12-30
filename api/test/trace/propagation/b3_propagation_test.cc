// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>
#include <cstdint>
#include <map>
#include <ostream>
#include <string>
#include <utility>
#include <vector>
#include "util.h"

#include "opentelemetry/context/context.h"
#include "opentelemetry/context/propagation/text_map_propagator.h"
#include "opentelemetry/context/runtime_context.h"
#include "opentelemetry/nostd/shared_ptr.h"
#include "opentelemetry/nostd/span.h"
#include "opentelemetry/nostd/string_view.h"
#include "opentelemetry/nostd/variant.h"
#include "opentelemetry/trace/context.h"
#include "opentelemetry/trace/default_span.h"
#include "opentelemetry/trace/propagation/b3_propagator.h"
#include "opentelemetry/trace/scope.h"
#include "opentelemetry/trace/span.h"
#include "opentelemetry/trace/span_context.h"
#include "opentelemetry/trace/span_id.h"
#include "opentelemetry/trace/span_metadata.h"
#include "opentelemetry/trace/trace_flags.h"
#include "opentelemetry/trace/trace_id.h"

using namespace opentelemetry;

namespace
{

class TextMapCarrierTest : public context::propagation::TextMapCarrier
{
public:
  nostd::string_view Get(nostd::string_view key) const noexcept override
  {
    auto it = headers_.find(std::string(key));
    if (it != headers_.end())
    {
      return nostd::string_view(it->second);
    }
    return "";
  }
  void Set(nostd::string_view key, nostd::string_view value) noexcept override
  {
    headers_[std::string(key)] = std::string(value);
  }

  std::map<std::string, std::string> headers_;
};

using MapB3Context = trace::propagation::B3Propagator;

static MapB3Context format = MapB3Context();

using MapB3ContextMultiHeader = trace::propagation::B3PropagatorMultiHeader;

static MapB3ContextMultiHeader formatMultiHeader = MapB3ContextMultiHeader();

TEST(B3PropagationTest, TraceFlagsBufferGeneration)
{
  EXPECT_EQ(MapB3Context::TraceFlagsFromHex("0"), trace::TraceFlags());
  EXPECT_EQ(MapB3Context::TraceFlagsFromHex("1"), trace::TraceFlags(trace::TraceFlags::kIsSampled));
}

TEST(B3PropagationTest, PropagateEmptyContext)
{
  TextMapCarrierTest carrier;
  context::Context ctx;
  format.Inject(carrier, ctx);
  EXPECT_TRUE(carrier.headers_.empty());
  formatMultiHeader.Inject(carrier, ctx);
  EXPECT_TRUE(carrier.headers_.empty());
}

TEST(B3PropagationTest, ExtractMissingHeaders)
{
  TextMapCarrierTest carrier;
  context::Context ctx;
  auto extracted = format.Extract(carrier, ctx);
  EXPECT_FALSE(nostd::holds_alternative<nostd::shared_ptr<trace::Span>>(
      extracted.GetValue(trace::kSpanKey)));
  extracted = formatMultiHeader.Extract(carrier, ctx);
  EXPECT_FALSE(nostd::holds_alternative<nostd::shared_ptr<trace::Span>>(
      extracted.GetValue(trace::kSpanKey)));
}

TEST(B3PropagationTest, PropagateInvalidContext)
{
  // Do not propagate invalid trace context.
  TextMapCarrierTest carrier;
  context::Context ctx{
      trace::kSpanKey,
      nostd::shared_ptr<trace::Span>(new trace::DefaultSpan(trace::SpanContext::GetInvalid()))};
  format.Inject(carrier, ctx);
  EXPECT_TRUE(carrier.headers_.count("b3") == 0);
  formatMultiHeader.Inject(carrier, ctx);
  EXPECT_TRUE(carrier.headers_.empty());
}

TEST(B3PropagationTest, ExtractInvalidMultiHeaderContext)
{
  const std::vector<std::pair<std::string, std::string>> identities = {
      {"", "e457b5a2e4d86bd1"},
      {"80f198ee56343ba864fe8b2a57d3eff7", ""},
      {"00000000000000000000000000000000", "e457b5a2e4d86bd1"},
      {"80f198ee56343ba864fe8b2a57d3eff7", "0000000000000000"},
      {"0000000zzz0000000000000000000000", "e457b5a2e4d86bd1"},
      {"80f198ee56343ba864fe8b2a57d3eff7", "0000000zzz000000"},
  };
  trace::SpanContext span_context{MapB3Context::TraceIdFromHex("80f198ee56343ba864fe8b2a57d3eff7"),
                                  MapB3Context::SpanIdFromHex("e457b5a2e4d86bd1"),
                                  trace::TraceFlags{1}, false};
  nostd::shared_ptr<trace::Span> existing_span{new trace::DefaultSpan{span_context}};

  for (const auto &identity : identities)
  {
    SCOPED_TRACE(identity.first + ":" + identity.second);
    TextMapCarrierTest carrier;
    carrier.headers_["X-B3-Sampled"] = "1";
    if (!identity.first.empty())
    {
      carrier.headers_["X-B3-TraceId"] = identity.first;
    }
    if (!identity.second.empty())
    {
      carrier.headers_["X-B3-SpanId"] = identity.second;
    }

    context::Context empty_context;
    auto extracted = formatMultiHeader.Extract(carrier, empty_context);
    EXPECT_FALSE(nostd::holds_alternative<nostd::shared_ptr<trace::Span>>(
        extracted.GetValue(trace::kSpanKey)));

    context::Context existing_context{trace::kSpanKey, existing_span};
    extracted       = formatMultiHeader.Extract(carrier, existing_context);
    auto span_value = extracted.GetValue(trace::kSpanKey);
    ASSERT_TRUE(nostd::holds_alternative<nostd::shared_ptr<trace::Span>>(span_value));
    EXPECT_EQ(nostd::get<nostd::shared_ptr<trace::Span>>(span_value).get(), existing_span.get());
  }
}

TEST(B3PropagationTest, ExtractInvalidContext)
{
  TextMapCarrierTest carrier;
  carrier.headers_      = {{"b3", "00000000000000000000000000000000-0000000000000000-0"}};
  context::Context ctx1 = context::Context{};
  context::Context ctx2 = format.Extract(carrier, ctx1);
  auto ctx2_span        = ctx2.GetValue(trace::kSpanKey);
  EXPECT_FALSE(nostd::holds_alternative<nostd::shared_ptr<trace::Span>>(ctx2_span));
}

TEST(B3PropagationTest, DoNotOverwriteContextWithInvalidSpan)
{
  TextMapCarrierTest carrier;
  constexpr uint8_t buf_span[]  = {1, 2, 3, 4, 5, 6, 7, 8};
  constexpr uint8_t buf_trace[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
  trace::SpanContext span_context{trace::TraceId{buf_trace}, trace::SpanId{buf_span},
                                  trace::TraceFlags{true}, false};
  nostd::shared_ptr<trace::Span> sp{new trace::DefaultSpan{span_context}};

  // Make sure this invalid span does not overwrite the active span context
  carrier.headers_ = {{"b3", "00000000000000000000000000000000-0000000000000000-0"}};
  context::Context ctx1{trace::kSpanKey, sp};
  context::Context ctx2 = format.Extract(carrier, ctx1);
  auto ctx2_span        = ctx2.GetValue(trace::kSpanKey);
  auto span             = nostd::get<nostd::shared_ptr<trace::Span>>(ctx2_span);

  EXPECT_EQ(Hex(span->GetContext().trace_id()), "0102030405060708090a0b0c0d0e0f10");
}

TEST(B3PropagationTest, DoNotExtractWithInvalidHex)
{
  TextMapCarrierTest carrier;
  carrier.headers_      = {{"b3", "0000000zzz0000000000000000000000-0000000zzz000000-1"}};
  context::Context ctx1 = context::Context{};
  context::Context ctx2 = format.Extract(carrier, ctx1);
  auto ctx2_span        = ctx2.GetValue(trace::kSpanKey);
  EXPECT_FALSE(nostd::holds_alternative<nostd::shared_ptr<trace::Span>>(ctx2_span));
}

TEST(B3PropagationTest, SetRemoteSpan)
{
  TextMapCarrierTest carrier;
  carrier.headers_ = {
      {"b3", "80f198ee56343ba864fe8b2a57d3eff7-e457b5a2e4d86bd1-1-05e3ac9a4f6e3b90"}};
  context::Context ctx1 = context::Context{};
  context::Context ctx2 = format.Extract(carrier, ctx1);

  auto ctx2_span = ctx2.GetValue(trace::kSpanKey);
  EXPECT_TRUE(nostd::holds_alternative<nostd::shared_ptr<trace::Span>>(ctx2_span));

  auto span = nostd::get<nostd::shared_ptr<trace::Span>>(ctx2_span);

  EXPECT_EQ(Hex(span->GetContext().trace_id()), "80f198ee56343ba864fe8b2a57d3eff7");
  EXPECT_EQ(Hex(span->GetContext().span_id()), "e457b5a2e4d86bd1");
  EXPECT_EQ(span->GetContext().IsSampled(), true);
  EXPECT_EQ(span->GetContext().IsRemote(), true);
}

TEST(B3PropagationTest, SetRemoteSpan_TraceIdShort)
{
  TextMapCarrierTest carrier;
  carrier.headers_      = {{"b3", "80f198ee56343ba8-e457b5a2e4d86bd1-1-05e3ac9a4f6e3b90"}};
  context::Context ctx1 = context::Context{};
  context::Context ctx2 = format.Extract(carrier, ctx1);

  auto ctx2_span = ctx2.GetValue(trace::kSpanKey);
  EXPECT_TRUE(nostd::holds_alternative<nostd::shared_ptr<trace::Span>>(ctx2_span));

  auto span = nostd::get<nostd::shared_ptr<trace::Span>>(ctx2_span);

  EXPECT_EQ(Hex(span->GetContext().trace_id()), "000000000000000080f198ee56343ba8");
  EXPECT_EQ(Hex(span->GetContext().span_id()), "e457b5a2e4d86bd1");
  EXPECT_EQ(span->GetContext().IsSampled(), true);
  EXPECT_EQ(span->GetContext().IsRemote(), true);
}

TEST(B3PropagationTest, SetRemoteSpan_SingleHeaderNoFlags)
{
  TextMapCarrierTest carrier;
  carrier.headers_      = {{"b3", "80f198ee56343ba864fe8b2a57d3eff7-e457b5a2e4d86bd1"}};
  context::Context ctx1 = context::Context{};
  context::Context ctx2 = format.Extract(carrier, ctx1);

  auto ctx2_span = ctx2.GetValue(trace::kSpanKey);
  EXPECT_TRUE(nostd::holds_alternative<nostd::shared_ptr<trace::Span>>(ctx2_span));

  auto span = nostd::get<nostd::shared_ptr<trace::Span>>(ctx2_span);

  EXPECT_EQ(Hex(span->GetContext().trace_id()), "80f198ee56343ba864fe8b2a57d3eff7");
  EXPECT_EQ(Hex(span->GetContext().span_id()), "e457b5a2e4d86bd1");
  EXPECT_EQ(span->GetContext().IsSampled(), false);
  EXPECT_EQ(span->GetContext().IsRemote(), true);
}

TEST(B3PropagationTest, SetRemoteSpanMultiHeader)
{
  TextMapCarrierTest carrier;
  carrier.headers_      = {{"X-B3-TraceId", "80f198ee56343ba864fe8b2a57d3eff7"},
                           {"X-B3-SpanId", "e457b5a2e4d86bd1"},
                           {"X-B3-Sampled", "1"}};
  context::Context ctx1 = context::Context{};
  context::Context ctx2 = format.Extract(carrier, ctx1);

  auto ctx2_span = ctx2.GetValue(trace::kSpanKey);
  EXPECT_TRUE(nostd::holds_alternative<nostd::shared_ptr<trace::Span>>(ctx2_span));

  auto span = nostd::get<nostd::shared_ptr<trace::Span>>(ctx2_span);

  EXPECT_EQ(Hex(span->GetContext().trace_id()), "80f198ee56343ba864fe8b2a57d3eff7");
  EXPECT_EQ(Hex(span->GetContext().span_id()), "e457b5a2e4d86bd1");
  EXPECT_EQ(span->GetContext().IsSampled(), true);
  EXPECT_EQ(span->GetContext().IsRemote(), true);
}

TEST(B3PropagationTest, GetCurrentSpan)
{
  TextMapCarrierTest carrier;
  constexpr uint8_t buf_span[]  = {1, 2, 3, 4, 5, 6, 7, 8};
  constexpr uint8_t buf_trace[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
  trace::SpanContext span_context{trace::TraceId{buf_trace}, trace::SpanId{buf_span},
                                  trace::TraceFlags{true}, false};
  nostd::shared_ptr<trace::Span> sp{new trace::DefaultSpan{span_context}};

  // Set `sp` as the currently active span, which must be used by `Inject`.
  trace::Scope scoped_span{sp};

  format.Inject(carrier, context::RuntimeContext::GetCurrent());
  EXPECT_EQ(carrier.headers_["b3"], "0102030405060708090a0b0c0d0e0f10-0102030405060708-1");
}

TEST(B3PropagationTest, GetCurrentSpanMultiHeader)
{
  TextMapCarrierTest carrier;
  constexpr uint8_t buf_span[]  = {1, 2, 3, 4, 5, 6, 7, 8};
  constexpr uint8_t buf_trace[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
  trace::SpanContext span_context{trace::TraceId{buf_trace}, trace::SpanId{buf_span},
                                  trace::TraceFlags{true}, false};
  nostd::shared_ptr<trace::Span> sp{new trace::DefaultSpan{span_context}};

  // Set `sp` as the currently active span, which must be used by `Inject`.
  trace::Scope scoped_span{sp};

  formatMultiHeader.Inject(carrier, context::RuntimeContext::GetCurrent());
  EXPECT_EQ(carrier.headers_["X-B3-TraceId"], "0102030405060708090a0b0c0d0e0f10");
  EXPECT_EQ(carrier.headers_["X-B3-SpanId"], "0102030405060708");
  EXPECT_EQ(carrier.headers_["X-B3-Sampled"], "1");
}

struct InjectSampledTestData
{
  uint8_t flags;
  const char *expected_sampled;

  friend void PrintTo(const InjectSampledTestData &data, std::ostream *os)
  {
    *os << "(flags=" << static_cast<int>(data.flags) << ",sampled=" << data.expected_sampled << ")";
  }
};

class B3InjectSampledTest : public ::testing::TestWithParam<InjectSampledTestData>
{
protected:
  static context::Context MakeContext(uint8_t flags)
  {
    constexpr uint8_t buf_span[]  = {1, 2, 3, 4, 5, 6, 7, 8};
    constexpr uint8_t buf_trace[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    trace::SpanContext span_context{trace::TraceId{buf_trace}, trace::SpanId{buf_span},
                                    trace::TraceFlags{flags}, false};
    nostd::shared_ptr<trace::Span> sp{new trace::DefaultSpan{span_context}};
    context::Context empty{};
    return trace::SetSpan(empty, sp);
  }
};

TEST_P(B3InjectSampledTest, MultiHeaderInjectsSamplingDecision)
{
  const InjectSampledTestData param = GetParam();
  trace::propagation::B3PropagatorMultiHeader multi_header{};
  TextMapCarrierTest carrier{};
  multi_header.Inject(carrier, MakeContext(param.flags));
  EXPECT_EQ(carrier.headers_["X-B3-Sampled"], param.expected_sampled);
}

TEST_P(B3InjectSampledTest, MultiHeaderRoundTripKeepsSampled)
{
  const InjectSampledTestData param = GetParam();
  trace::propagation::B3PropagatorMultiHeader multi_header{};
  TextMapCarrierTest carrier{};
  multi_header.Inject(carrier, MakeContext(param.flags));
  context::Context empty{};
  auto extracted = multi_header.Extract(carrier, empty);
  EXPECT_EQ(trace::GetSpan(extracted)->GetContext().IsSampled(),
            std::string(param.expected_sampled) == "1");
}

TEST_P(B3InjectSampledTest, SingleHeaderInjectsSamplingDecision)
{
  const InjectSampledTestData param = GetParam();
  trace::propagation::B3Propagator single_header{};
  TextMapCarrierTest carrier{};
  single_header.Inject(carrier, MakeContext(param.flags));
  EXPECT_EQ(
      carrier.headers_["b3"],
      std::string("0102030405060708090a0b0c0d0e0f10-0102030405060708-") + param.expected_sampled);
}

INSTANTIATE_TEST_SUITE_P(
    B3InjectSampledTestCases,
    B3InjectSampledTest,
    ::testing::Values(InjectSampledTestData{0, "0"},
                      InjectSampledTestData{trace::TraceFlags::kIsSampled, "1"},
                      InjectSampledTestData{trace::TraceFlags::kIsRandom, "0"},
                      InjectSampledTestData{static_cast<uint8_t>(trace::TraceFlags::kIsSampled |
                                                                 trace::TraceFlags::kIsRandom),
                                            "1"}));

}  // namespace
