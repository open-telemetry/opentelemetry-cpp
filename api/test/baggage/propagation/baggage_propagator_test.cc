
// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>
#include <initializer_list>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "opentelemetry/baggage/baggage.h"
#include "opentelemetry/baggage/baggage_context.h"
#include "opentelemetry/baggage/propagation/baggage_propagator.h"
#include "opentelemetry/context/context.h"
#include "opentelemetry/context/propagation/text_map_propagator.h"
#include "opentelemetry/nostd/function_ref.h"
#include "opentelemetry/nostd/shared_ptr.h"
#include "opentelemetry/nostd/string_view.h"

using namespace opentelemetry;
using namespace opentelemetry::baggage::propagation;

namespace
{

class BaggageCarrierTest : public context::propagation::TextMapCarrier
{
public:
  BaggageCarrierTest() = default;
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

static BaggagePropagator format;

TEST(BaggagePropagatorTest, DoesNotPropagateHeaderInjection)
{
  for (const auto *payload : {"bad=value;a\r\nX-Injected: 1",
                              "bad=value;a\r\n\r\nGET /smuggled HTTP/1.1\r\nHost: localhost"})
  {
    BaggageCarrierTest inbound;
    inbound.Set("baggage", std::string(payload) + ",good=ok;flag");
    context::Context base;
    auto extracted = format.Extract(inbound, base);
    BaggageCarrierTest outbound;
    format.Inject(outbound, extracted);
    EXPECT_EQ(outbound.Get("baggage"), "good=ok;flag");
  }
}

TEST(BaggagePropagatorTest, ExtractNoBaggageHeader)
{
  BaggageCarrierTest carrier;
  carrier.headers_      = {};
  context::Context ctx1 = context::Context{};
  context::Context ctx2 = format.Extract(carrier, ctx1);
  auto ctx2_baggage     = baggage::GetBaggage(ctx2);
  EXPECT_EQ(ctx2_baggage->ToHeader(), "");
}

TEST(BaggagePropagatorTest, ExtractEmptyOrInvalidHeaderPreservesBaggage)
{
  auto original_baggage = baggage::Baggage::FromHeader("key=value");
  context::Context base;
  auto ctx = baggage::SetBaggage(base, original_baggage);

  for (const auto *header : {"", "invalid_header"})
  {
    BaggageCarrierTest carrier;
    carrier.Set(baggage::kBaggageHeader, header);
    auto extracted = format.Extract(carrier, ctx);
    EXPECT_EQ(baggage::GetBaggage(extracted), original_baggage);
    EXPECT_EQ(baggage::GetBaggage(ctx), original_baggage);
  }
}

TEST(BaggagePropagatorTest, InjectNullBaggage)
{
  BaggageCarrierTest carrier;
  context::Context base;
  auto ctx = baggage::SetBaggage(base, nostd::shared_ptr<baggage::Baggage>{});

  format.Inject(carrier, ctx);

  EXPECT_TRUE(carrier.headers_.empty());
}

TEST(BaggagePropagatorTest, ExtractAndInjectBaggage)
{
  // create a header with one entry larger than kMaxKeyValueSize, which still fits in kMaxSize
  std::string large_entry_baggage_header =
      std::string(baggage::Baggage::kMaxKeyValueSize / 2 + 1, 'k') + "=" +
      std::string(baggage::Baggage::kMaxKeyValueSize / 2 + 1, 'v');
  // create header string for baggage larger than allowed size (kMaxSize)
  std::string very_large_baggage_header = std::string(baggage::Baggage::kMaxSize / 2 + 1, 'k') +
                                          "=" +
                                          std::string(baggage::Baggage::kMaxSize / 2 + 1, 'v');

  std::map<std::string, std::string> baggages = {
      {"key1=val1,key2=val2", "key1=val1,key2=val2"},                // valid header
      {"key1 =   val1,  key2 =val2   ", "key1=val1,key2=val2"},      // valid header with spaces
      {"key1=val1,key2=val2;prop=1", "key1=val1,key2=val2;prop=1"},  // valid header with properties
      {"key%2C1=val1,key2=val2%2Cval3",
       "key%2C1=val1,key2=val2%2Cval3"},                      // valid header with url escape
      {"key1=val1,key2=val2,a,val3", "key1=val1,key2=val2"},  // valid header with invalid value
      {"key1=,key2=val2", "key1=,key2=val2"},                 // valid header with empty value
      {"invalid_header", ""},                                 // invalid header
      // a single large entry within kMaxSize is kept
      {large_entry_baggage_header, large_entry_baggage_header},
      {very_large_baggage_header, ""}};  // baggage header larger than allowed size.

  for (const auto &baggage : baggages)
  {
    BaggageCarrierTest carrier1;
    carrier1.headers_[baggage::kBaggageHeader] = baggage.first;
    context::Context ctx1                      = context::Context{};
    context::Context ctx2                      = format.Extract(carrier1, ctx1);

    BaggageCarrierTest carrier2;
    format.Inject(carrier2, ctx2);
    EXPECT_EQ(carrier2.headers_[baggage::kBaggageHeader], baggage.second);

    std::vector<std::string> fields;
    format.Fields([&fields](nostd::string_view field) {
      fields.emplace_back(field.data());
      return true;
    });
    EXPECT_EQ(fields.size(), 1);
    EXPECT_EQ(fields[0], baggage::kBaggageHeader);
  }
}

TEST(BaggagePropagatorTest, PreserveSpaceAndPlusOnExtractAndInject)
{
  struct
  {
    const char *header;
    const char *key;
    const char *value;
    const char *forwarded_header;
  } testcases[] = {
      {"expr=1+1", "expr", "1+1", "expr=1%2B1"},
      {"key+name=hello+world", "key+name", "hello+world", "key%2Bname=hello%2Bworld"},
      {"key%2Bname=hello%2bworld", "key+name", "hello+world", "key%2Bname=hello%2Bworld"},
      {"key%20name=hello%20world", "key name", "hello world", "key%20name=hello%20world"},
      {"key+%20%2B=1+%20%2B1;p=+%20%2B", "key+ +", "1+ +1;p=+%20%2B",
       "key%2B%20%2B=1%2B%20%2B1;p=+%20%2B"}};

  for (const auto &testcase : testcases)
  {
    SCOPED_TRACE(testcase.header);
    BaggageCarrierTest inbound;
    inbound.Set(baggage::kBaggageHeader, testcase.header);
    context::Context base;
    auto extracted = format.Extract(inbound, base);
    std::string value;
    ASSERT_TRUE(baggage::GetBaggage(extracted)->GetValue(testcase.key, value));
    EXPECT_EQ(value, testcase.value);

    BaggageCarrierTest outbound;
    format.Inject(outbound, extracted);
    EXPECT_EQ(outbound.Get(baggage::kBaggageHeader), testcase.forwarded_header);

    auto round_tripped = format.Extract(outbound, base);
    ASSERT_TRUE(baggage::GetBaggage(round_tripped)->GetValue(testcase.key, value));
    EXPECT_EQ(value, testcase.value);
  }
}

TEST(BaggagePropagatorTest, InjectEmptyHeader)
{
  // Test Missing baggage from context
  BaggageCarrierTest carrier;
  context::Context ctx = context::Context{};
  format.Inject(carrier, ctx);
  EXPECT_EQ(carrier.headers_.find(baggage::kBaggageHeader), carrier.headers_.end());

  {
    // Test empty baggage in context
    BaggageCarrierTest carrier1;
    carrier1.headers_[baggage::kBaggageHeader] = "";
    context::Context ctx1                      = context::Context{};
    context::Context ctx2                      = format.Extract(carrier1, ctx1);
    format.Inject(carrier, ctx2);
    EXPECT_EQ(carrier.headers_.find(baggage::kBaggageHeader), carrier.headers_.end());
  }
  {
    // Invalid baggage in context
    BaggageCarrierTest carrier1;
    carrier1.headers_[baggage::kBaggageHeader] = "InvalidBaggageData";
    context::Context ctx1                      = context::Context{};
    context::Context ctx2                      = format.Extract(carrier1, ctx1);

    format.Inject(carrier, ctx2);
    EXPECT_EQ(carrier.headers_.find(baggage::kBaggageHeader), carrier.headers_.end());
  }
}

}  // namespace
