// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "opentelemetry/common/attribute_value.h"
#include "opentelemetry/common/key_value_iterable_view.h"
#include "opentelemetry/common/timestamp.h"
#include "opentelemetry/exporters/otlp/otlp_recordable.h"
#include "opentelemetry/exporters/otlp/otlp_recordable_utils.h"
#include "opentelemetry/nostd/shared_ptr.h"
#include "opentelemetry/nostd/span.h"
#include "opentelemetry/nostd/string_view.h"
#include "opentelemetry/nostd/utility.h"
#include "opentelemetry/nostd/variant.h"
#include "opentelemetry/sdk/common/empty_attributes.h"
#include "opentelemetry/sdk/instrumentationscope/instrumentation_scope.h"
#include "opentelemetry/sdk/resource/resource.h"
#include "opentelemetry/sdk/trace/recordable.h"
#include "opentelemetry/sdk/trace/span_limits.h"
#include "opentelemetry/trace/span_context.h"
#include "opentelemetry/trace/span_id.h"
#include "opentelemetry/trace/span_metadata.h"
#include "opentelemetry/trace/trace_flags.h"
#include "opentelemetry/trace/trace_id.h"
#include "opentelemetry/trace/trace_state.h"
#include "opentelemetry/version.h"

#if defined(__GNUC__)
// GCC raises -Wsuggest-override warnings on GTest,
// in code related to TYPED_TEST() .
#  pragma GCC diagnostic ignored "-Wsuggest-override"
#endif

// clang-format off
#include "opentelemetry/exporters/otlp/protobuf_include_prefix.h" // IWYU pragma: keep
// IWYU pragma: no_include "net/proto2/public/repeated_field.h"
// IWYU pragma: no_include <google/protobuf/repeated_ptr_field.h>
#include "opentelemetry/proto/collector/trace/v1/trace_service.pb.h"
#include "opentelemetry/proto/common/v1/common.pb.h"
#include "opentelemetry/proto/resource/v1/resource.pb.h"
#include "opentelemetry/proto/trace/v1/trace.pb.h"
#include "opentelemetry/exporters/otlp/protobuf_include_suffix.h" // IWYU pragma: keep
// clang-format on

OPENTELEMETRY_BEGIN_NAMESPACE
namespace exporter
{
namespace otlp
{
namespace trace_api = opentelemetry::trace;
namespace trace_sdk = opentelemetry::sdk::trace;
namespace resource  = opentelemetry::sdk::resource;
namespace proto     = opentelemetry::proto;

TEST(OtlpRecordable, SetIdentity)
{
  constexpr uint8_t trace_id_buf[]       = {1, 2, 3, 4, 5, 6, 7, 8, 1, 2, 3, 4, 5, 6, 7, 8};
  constexpr uint8_t span_id_buf[]        = {1, 2, 3, 4, 5, 6, 7, 8};
  constexpr uint8_t parent_span_id_buf[] = {8, 7, 6, 5, 4, 3, 2, 1};
  trace_api::TraceId trace_id{trace_id_buf};
  trace_api::SpanId span_id{span_id_buf};
  trace_api::SpanId parent_span_id{parent_span_id_buf};
  const auto trace_state = trace_api::TraceState::GetDefault()->Set("key1", "value");
  const trace_api::SpanContext span_context{
      trace_id, span_id, trace_api::TraceFlags{trace_api::TraceFlags::kIsSampled}, true,
      trace_state};

  OtlpRecordable rec;

  rec.SetIdentity(span_context, parent_span_id);

  EXPECT_EQ(rec.span().trace_id(), std::string(reinterpret_cast<const char *>(trace_id.Id().data()),
                                               trace::TraceId::kSize));
  EXPECT_EQ(rec.span().span_id(),
            std::string(reinterpret_cast<const char *>(span_id.Id().data()), trace::SpanId::kSize));
  EXPECT_EQ(rec.span().trace_state(), "key1=value");
  EXPECT_EQ(rec.span().parent_span_id(),
            std::string(reinterpret_cast<const char *>(parent_span_id.Id().data()),
                        trace::SpanId::kSize));

  OtlpRecordable rec_invalid_parent;

  constexpr uint8_t invalid_parent_span_id_buf[] = {0, 0, 0, 0, 0, 0, 0, 0};
  trace_api::SpanId invalid_parent_span_id{invalid_parent_span_id_buf};
  rec_invalid_parent.SetIdentity(span_context, invalid_parent_span_id);

  EXPECT_EQ(rec_invalid_parent.span().parent_span_id(), std::string{});
}

TEST(OtlpRecordable, SetSpanKind)
{
  OtlpRecordable rec;
  trace_api::SpanKind span_kind = trace_api::SpanKind::kServer;
  rec.SetSpanKind(span_kind);
  EXPECT_EQ(rec.span().kind(), proto::trace::v1::Span_SpanKind::Span_SpanKind_SPAN_KIND_SERVER);
}

TEST(OtlpRecordable, SetInstrumentationScope)
{
  OtlpRecordable rec;
  auto inst_lib = trace_sdk::InstrumentationScope::Create("test", "v1");
  rec.SetInstrumentationScope(*inst_lib);
  auto proto_instr_libr = rec.GetProtoInstrumentationScope();
  EXPECT_EQ(proto_instr_libr.name(), inst_lib->GetName());
  EXPECT_EQ(proto_instr_libr.version(), inst_lib->GetVersion());
}

TEST(OtlpRecordable, SetInstrumentationLibraryWithSchemaURL)
{
  OtlpRecordable rec;
  const std::string expected_schema_url{"https://opentelemetry.io/schemas/1.11.0"};
  auto inst_lib = trace_sdk::InstrumentationScope::Create("test", "v1", expected_schema_url);
  rec.SetInstrumentationScope(*inst_lib);
  EXPECT_EQ(expected_schema_url, rec.GetInstrumentationLibrarySchemaURL());
}

TEST(OtlpRecordable, SetInstrumentationScopeWithAttributes)
{
  exporter::otlp::OtlpRecordable rec;

  auto inst_lib = trace_sdk::InstrumentationScope::Create(
      "test_scope_name", "test_version", "test_schema_url", {{"test_key", "test_value"}});

  ASSERT_EQ(inst_lib->GetAttributes().size(), 1);

  rec.SetInstrumentationScope(*inst_lib);

  const auto proto_instr_libr = rec.GetProtoInstrumentationScope();
  EXPECT_EQ("test_scope_name", proto_instr_libr.name());
  EXPECT_EQ("test_version", proto_instr_libr.version());

  ASSERT_EQ(proto_instr_libr.attributes_size(), 1);
  const auto &proto_attributes = proto_instr_libr.attributes(0);
  // Requires protoc 3.15.0
  // ASSERT_TRUE(proto_attributes.value().has_string_value());
  EXPECT_EQ("test_key", proto_attributes.key());
  EXPECT_EQ("test_value", proto_attributes.value().string_value());
}

TEST(OtlpRecordable, SetStartTime)
{
  OtlpRecordable rec;
  std::chrono::system_clock::time_point start_time = std::chrono::system_clock::now();
  common::SystemTimestamp start_timestamp(start_time);

  uint64_t unix_start =
      std::chrono::duration_cast<std::chrono::nanoseconds>(start_time.time_since_epoch()).count();

  rec.SetStartTime(start_timestamp);
  EXPECT_EQ(rec.span().start_time_unix_nano(), unix_start);
}

TEST(OtlpRecordable, SetDuration)
{
  OtlpRecordable rec;
  // Start time is 0
  common::SystemTimestamp start_timestamp;

  std::chrono::nanoseconds duration(10);
  uint64_t unix_end = duration.count();

  rec.SetStartTime(start_timestamp);
  rec.SetDuration(duration);

  EXPECT_EQ(rec.span().end_time_unix_nano(), unix_end);
}

TEST(OtlpRecordable, SetStatus)
{
  OtlpRecordable rec1;
  trace::StatusCode code_error(trace::StatusCode::kError);
  nostd::string_view description = "For test";
  rec1.SetStatus(code_error, description);

  EXPECT_EQ(rec1.span().status().code(), proto::trace::v1::Status_StatusCode(code_error));
  EXPECT_EQ(rec1.span().status().message(), description);

  OtlpRecordable rec2;
  trace::StatusCode code_ok(trace::StatusCode::kOk);
  rec2.SetStatus(code_ok, description);
  EXPECT_EQ(rec2.span().status().code(), proto::trace::v1::Status_StatusCode(code_ok));
  EXPECT_EQ(rec2.span().status().message(), "");
}

TEST(OtlpRecordable, SetStatusClearsStaleMessage)
{
  OtlpRecordable rec;
  rec.SetStatus(trace::StatusCode::kError, "boom");
  EXPECT_EQ(rec.span().status().message(), "boom");

  rec.SetStatus(trace::StatusCode::kOk, "");
  EXPECT_EQ(rec.span().status().code(),
            proto::trace::v1::Status_StatusCode(trace::StatusCode::kOk));
  EXPECT_EQ(rec.span().status().message(), "");
}

TEST(OtlpRecordable, SetTraceFlags)
{
  OtlpRecordable rec;
  // OTLP stores the W3C trace-flags bits on the exported span so downstream
  // processors can observe the random flag.
  trace_api::TraceFlags flags{
      static_cast<uint8_t>(trace_api::TraceFlags::kIsSampled | trace_api::TraceFlags::kIsRandom)};

  rec.SetTraceFlags(flags);

  EXPECT_EQ(rec.span().flags(), static_cast<uint32_t>(flags.flags()));
}

TEST(OtlpRecordable, AddEventDefault)
{
  OtlpRecordable rec;
  nostd::string_view name = "Test Event";

  std::chrono::system_clock::time_point event_time = std::chrono::system_clock::now();
  common::SystemTimestamp event_timestamp(event_time);

  rec.sdk::trace::Recordable::AddEvent(name, event_timestamp);

  uint64_t unix_event_time =
      std::chrono::duration_cast<std::chrono::nanoseconds>(event_time.time_since_epoch()).count();

  EXPECT_EQ(rec.span().events(0).name(), name);
  EXPECT_EQ(rec.span().events(0).time_unix_nano(), unix_event_time);
  EXPECT_EQ(rec.span().events(0).attributes().size(), 0);
}

TEST(OtlpRecordable, AddEventWithAttributes)
{
  OtlpRecordable rec;
  const int kNumAttributes              = 3;
  std::string keys[kNumAttributes]      = {"attr1", "attr2", "attr3"};
  int values[kNumAttributes]            = {4, 7, 23};
  std::map<std::string, int> attributes = {
      {keys[0], values[0]}, {keys[1], values[1]}, {keys[2], values[2]}};

  rec.AddEvent("Test Event", std::chrono::system_clock::now(),
               common::KeyValueIterableView<std::map<std::string, int>>(attributes));

  for (int i = 0; i < kNumAttributes; i++)
  {
    EXPECT_EQ(rec.span().events(0).attributes(i).key(), keys[i]);
    EXPECT_EQ(rec.span().events(0).attributes(i).value().int_value(), values[i]);
  }
}

TEST(OtlpRecordable, AddLink)
{
  OtlpRecordable rec;
  const int kNumAttributes              = 3;
  std::string keys[kNumAttributes]      = {"attr1", "attr2", "attr3"};
  int values[kNumAttributes]            = {5, 12, 40};
  std::map<std::string, int> attributes = {
      {keys[0], values[0]}, {keys[1], values[1]}, {keys[2], values[2]}};

  auto trace_id = rec.span().trace_id();
  auto span_id  = rec.span().span_id();

  trace::TraceFlags flags;
  std::string trace_state_header = "k1=v1,k2=v2";
  auto ts                        = trace::TraceState::FromHeader(trace_state_header);

  rec.AddLink(trace::SpanContext(trace::TraceId(), trace::SpanId(), flags, false, ts),
              common::KeyValueIterableView<std::map<std::string, int>>(attributes));

  EXPECT_EQ(rec.span().trace_id(), trace_id);
  EXPECT_EQ(rec.span().span_id(), span_id);
  EXPECT_EQ(rec.span().links(0).trace_state(), trace_state_header);
  for (int i = 0; i < kNumAttributes; i++)
  {
    EXPECT_EQ(rec.span().links(0).attributes(i).key(), keys[i]);
    EXPECT_EQ(rec.span().links(0).attributes(i).value().int_value(), values[i]);
  }
}

TEST(OtlpRecordable, AddLinkPopulatesFlags)
{
  OtlpRecordable rec;

  constexpr uint8_t trace_id_buf[] = {1, 2, 3, 4, 5, 6, 7, 8, 1, 2, 3, 4, 5, 6, 7, 8};
  constexpr uint8_t span_id_buf[]  = {1, 2, 3, 4, 5, 6, 7, 8};
  const trace_api::TraceId trace_id{trace_id_buf};
  const trace_api::SpanId span_id{span_id_buf};

  const auto sampled_random_flags = trace_api::TraceFlags{
      static_cast<uint8_t>(trace_api::TraceFlags::kIsSampled | trace_api::TraceFlags::kIsRandom)};

  // Remote link: trace flags in bits 0-7, HAS_IS_REMOTE and IS_REMOTE in bits 8-9.
  rec.AddLink(trace_api::SpanContext(trace_id, span_id, sampled_random_flags, true),
              opentelemetry::sdk::GetEmptyAttributes());

  const auto expected_remote_flags =
      static_cast<uint32_t>(proto::trace::v1::SPAN_FLAGS_TRACE_FLAGS_MASK &
                            sampled_random_flags.flags()) |
      proto::trace::v1::SPAN_FLAGS_CONTEXT_HAS_IS_REMOTE_MASK |
      proto::trace::v1::SPAN_FLAGS_CONTEXT_IS_REMOTE_MASK;
  EXPECT_EQ(rec.span().links(0).flags(), expected_remote_flags);

  // Local link: HAS_IS_REMOTE set, IS_REMOTE clear.
  rec.AddLink(
      trace_api::SpanContext(trace_id, span_id,
                             trace_api::TraceFlags{trace_api::TraceFlags::kIsSampled}, false),
      opentelemetry::sdk::GetEmptyAttributes());

  const auto expected_local_flags =
      static_cast<uint32_t>(proto::trace::v1::SPAN_FLAGS_TRACE_FLAGS_MASK &
                            trace_api::TraceFlags{trace_api::TraceFlags::kIsSampled}.flags()) |
      proto::trace::v1::SPAN_FLAGS_CONTEXT_HAS_IS_REMOTE_MASK;
  EXPECT_EQ(rec.span().links(1).flags(), expected_local_flags);
}

TEST(OtlpRecordable, SetResource)
{
  OtlpRecordable rec;
  bool array_bool[]                                = {true, false, true};
  int32_t array_int[]                              = {1, 2, 3};
  double array_double[]                            = {1.1, 2.2, 3.3};
  opentelemetry::nostd::string_view array_string[] = {"str1", "str2", "str3"};

  resource::ResourceAttributes attributes{
      {"service.name", opentelemetry::nostd::string_view{"test-otlp"}},
      {"bool_value", true},
      {"int_value", 3},
      {"double_value", static_cast<double>(1.4)},
      {"bytes_value",
       opentelemetry::nostd::span<const uint8_t>{reinterpret_cast<const uint8_t *>("\1\0\3abc"),
                                                 6}},
      {"bool_array", opentelemetry::nostd::span<const bool>{array_bool}},
      {"int_array", opentelemetry::nostd::span<const int32_t>{array_int}},
      {"double_array", opentelemetry::nostd::span<const double>{array_double}},
      {"string_array",
       opentelemetry::nostd::span<const opentelemetry::nostd::string_view>{array_string}}};

  auto resource = resource::Resource::Create(attributes);
  rec.SetResource(resource);

  auto proto_resource          = rec.ProtoResource();
  size_t found_attribute_count = 0;
  for (int i = 0; i < proto_resource.attributes_size(); i++)
  {
    const auto &attr = proto_resource.attributes(static_cast<int>(i));
    if (attr.key() == "service.name")
    {
      EXPECT_EQ(attr.value().string_value(), std::string{"test-otlp"});
      ++found_attribute_count;
    }
    else if (attr.key() == "bool_value")
    {
      EXPECT_EQ(attr.value().bool_value(), true);
      ++found_attribute_count;
    }
    else if (attr.key() == "int_value")
    {
      EXPECT_EQ(attr.value().int_value(), 3);
      ++found_attribute_count;
    }
    else if (attr.key() == "double_value")
    {
      EXPECT_EQ(attr.value().double_value(), static_cast<double>(1.4));
      ++found_attribute_count;
    }
    else if (attr.key() == "bytes_value")
    {
      EXPECT_EQ(attr.value().bytes_value().size(), 6u);
      EXPECT_EQ(static_cast<uint8_t>(attr.value().bytes_value()[0]), 1);
      EXPECT_EQ(static_cast<uint8_t>(attr.value().bytes_value()[1]), 0);
      EXPECT_EQ(static_cast<uint8_t>(attr.value().bytes_value()[2]), 3);
      EXPECT_EQ(attr.value().bytes_value()[3], 'a');
      EXPECT_EQ(attr.value().bytes_value()[4], 'b');
      EXPECT_EQ(attr.value().bytes_value()[5], 'c');
      ++found_attribute_count;
    }
    else if (attr.key() == "bool_array")
    {
      EXPECT_EQ(attr.value().array_value().values_size(), 3);
      EXPECT_EQ(attr.value().array_value().values(0).bool_value(), true);
      EXPECT_EQ(attr.value().array_value().values(1).bool_value(), false);
      EXPECT_EQ(attr.value().array_value().values(2).bool_value(), true);
      ++found_attribute_count;
    }
    else if (attr.key() == "int_array")
    {
      EXPECT_EQ(attr.value().array_value().values_size(), 3);
      EXPECT_EQ(attr.value().array_value().values(0).int_value(), 1);
      EXPECT_EQ(attr.value().array_value().values(1).int_value(), 2);
      EXPECT_EQ(attr.value().array_value().values(2).int_value(), 3);
      ++found_attribute_count;
    }
    else if (attr.key() == "double_array")
    {
      EXPECT_EQ(attr.value().array_value().values_size(), 3);
      EXPECT_EQ(attr.value().array_value().values(0).double_value(), 1.1);
      EXPECT_EQ(attr.value().array_value().values(1).double_value(), 2.2);
      EXPECT_EQ(attr.value().array_value().values(2).double_value(), 3.3);
      ++found_attribute_count;
    }
    else if (attr.key() == "string_array")
    {
      EXPECT_EQ(attr.value().array_value().values_size(), 3);
      EXPECT_EQ(attr.value().array_value().values(0).string_value(), "str1");
      EXPECT_EQ(attr.value().array_value().values(1).string_value(), "str2");
      EXPECT_EQ(attr.value().array_value().values(2).string_value(), "str3");
      ++found_attribute_count;
    }
  }
  EXPECT_EQ(found_attribute_count, attributes.size());
}

TEST(OtlpRecordable, SetResourceWithSchemaURL)
{
  OtlpRecordable rec;
  const std::string service_name_key    = "service.name";
  const std::string service_name        = "test-otlp";
  const std::string expected_schema_url = "https://opentelemetry.io/schemas/1.11.0";
  auto resource =
      resource::Resource::Create({{service_name_key, service_name}}, expected_schema_url);
  rec.SetResource(resource);

  EXPECT_EQ(expected_schema_url, rec.GetResourceSchemaURL());
}

// Test non-int single types. Int single types are tested using templates (see IntAttributeTest)
TEST(OtlpRecordable, SetSingleAttribute)
{
  OtlpRecordable rec;
  nostd::string_view bool_key = "bool_attr";
  common::AttributeValue bool_val(true);
  rec.SetAttribute(bool_key, bool_val);

  nostd::string_view double_key = "double_attr";
  common::AttributeValue double_val(3.3);
  rec.SetAttribute(double_key, double_val);

  nostd::string_view str_key = "str_attr";
  common::AttributeValue str_val(nostd::string_view("Test"));
  rec.SetAttribute(str_key, str_val);

  nostd::string_view byte_key = "byte_attr";
  uint8_t byte_arr[]          = {'T', 'e', 's', 't'};
  common::AttributeValue byte_val(
      nostd::span<const uint8_t>{reinterpret_cast<const uint8_t *>(byte_arr), 4});
  rec.SetAttribute(byte_key, byte_val);

  EXPECT_EQ(rec.span().attributes(0).key(), bool_key);
  EXPECT_EQ(rec.span().attributes(0).value().bool_value(), nostd::get<bool>(bool_val));

  EXPECT_EQ(rec.span().attributes(1).key(), double_key);
  EXPECT_EQ(rec.span().attributes(1).value().double_value(), nostd::get<double>(double_val));

  EXPECT_EQ(rec.span().attributes(2).key(), str_key);
  EXPECT_EQ(rec.span().attributes(2).value().string_value(),
            nostd::get<nostd::string_view>(str_val).data());

  EXPECT_EQ(rec.span().attributes(3).key(), byte_key);
  EXPECT_EQ(rec.span().attributes(3).value().bytes_value().size(), 4u);
  EXPECT_EQ(rec.span().attributes(3).value().bytes_value()[0], 'T');
  EXPECT_EQ(rec.span().attributes(3).value().bytes_value()[1], 'e');
  EXPECT_EQ(rec.span().attributes(3).value().bytes_value()[2], 's');
  EXPECT_EQ(rec.span().attributes(3).value().bytes_value()[3], 't');
}

// Test non-int array types. Int array types are tested using templates (see IntAttributeTest)
TEST(OtlpRecordable, SetArrayAttribute)
{
  OtlpRecordable rec;
  const int kArraySize = 3;

  bool bool_arr[kArraySize] = {true, false, true};
  nostd::span<const bool> bool_span(bool_arr);
  rec.SetAttribute("bool_arr_attr", bool_span);

  double double_arr[kArraySize] = {22.3, 33.4, 44.5};
  nostd::span<const double> double_span(double_arr);
  rec.SetAttribute("double_arr_attr", double_span);

  nostd::string_view str_arr[kArraySize] = {"Hello", "World", "Test"};
  nostd::span<const nostd::string_view> str_span(str_arr);
  rec.SetAttribute("str_arr_attr", str_span);

  for (int i = 0; i < kArraySize; i++)
  {
    EXPECT_EQ(rec.span().attributes(0).value().array_value().values(i).bool_value(), bool_span[i]);
    EXPECT_EQ(rec.span().attributes(1).value().array_value().values(i).double_value(),
              double_span[i]);
    EXPECT_EQ(rec.span().attributes(2).value().array_value().values(i).string_value(), str_span[i]);
  }
}

// Test otlp resource populate request util
TEST(OtlpRecordable, PopulateRequest)
{
  std::unique_ptr<sdk::trace::Recordable> rec1 = std::make_unique<OtlpRecordable>();
  auto resource1 = resource::Resource::Create({{"service.name", "one"}});
  rec1->SetResource(resource1);
  auto inst_lib1 = trace_sdk::InstrumentationScope::Create("one", "1", "scope_schema",
                                                           {{"scope_key", "scope_value"}});
  rec1->SetInstrumentationScope(*inst_lib1);

  std::unique_ptr<sdk::trace::Recordable> rec2 = std::make_unique<OtlpRecordable>();
  auto resource2 = resource::Resource::Create({{"service.name", "two"}});
  rec2->SetResource(resource2);
  auto inst_lib2 = trace_sdk::InstrumentationScope::Create("two", "2");
  rec2->SetInstrumentationScope(*inst_lib2);

  // This has the same resource as rec2, but a different scope
  std::unique_ptr<sdk::trace::Recordable> rec3 = std::make_unique<OtlpRecordable>();
  rec3->SetResource(resource2);
  auto inst_lib3 = trace_sdk::InstrumentationScope::Create("three", "3");
  rec3->SetInstrumentationScope(*inst_lib3);

  proto::collector::trace::v1::ExportTraceServiceRequest req;
  std::vector<std::unique_ptr<sdk::trace::Recordable>> spans;
  spans.push_back(std::move(rec1));
  spans.push_back(std::move(rec2));
  spans.push_back(std::move(rec3));
  const nostd::span<std::unique_ptr<sdk::trace::Recordable>, 3> spans_span(spans.data(), 3);
  OtlpRecordableUtils::PopulateRequest(spans_span, &req);

  EXPECT_EQ(req.resource_spans().size(), 2);
  for (const auto &resource_spans : req.resource_spans())
  {
    ASSERT_GT(resource_spans.resource().attributes_size(), 0);
    const auto service_name     = resource_spans.resource().attributes(0).value().string_value();
    const auto scope_spans_size = resource_spans.scope_spans().size();
    if (service_name == "one")
    {
      ASSERT_GT(resource_spans.scope_spans_size(), 0);
      const auto &scope_one = resource_spans.scope_spans(0).scope();

      EXPECT_EQ(scope_spans_size, 1);
      EXPECT_EQ(scope_one.name(), "one");
      EXPECT_EQ(scope_one.version(), "1");

      ASSERT_EQ(scope_one.attributes_size(), 1);
      const auto &scope_attribute = scope_one.attributes(0);

      EXPECT_EQ(scope_attribute.key(), "scope_key");
      EXPECT_EQ(scope_attribute.value().string_value(), "scope_value");
    }
    if (service_name == "two")
    {
      EXPECT_EQ(scope_spans_size, 2);
    }
  }
}

// Test otlp resource populate request util with missing data
TEST(OtlpRecordable, PopulateRequestMissing)
{
  // Missing scope
  std::unique_ptr<sdk::trace::Recordable> rec1 = std::make_unique<OtlpRecordable>();
  auto resource1 = resource::Resource::Create({{"service.name", "one"}});
  rec1->SetResource(resource1);

  // Missing resource
  std::unique_ptr<sdk::trace::Recordable> rec2 = std::make_unique<OtlpRecordable>();
  auto inst_lib2 = trace_sdk::InstrumentationScope::Create("two", "2");
  rec2->SetInstrumentationScope(*inst_lib2);

  proto::collector::trace::v1::ExportTraceServiceRequest req;
  std::vector<std::unique_ptr<sdk::trace::Recordable>> spans;
  spans.push_back(std::move(rec1));
  spans.push_back(std::move(rec2));
  const nostd::span<std::unique_ptr<sdk::trace::Recordable>, 2> spans_span(spans.data(), 2);
  OtlpRecordableUtils::PopulateRequest(spans_span, &req);

  EXPECT_EQ(req.resource_spans().size(), 2);
  for (const auto &resource_spans : req.resource_spans())
  {
    // Both should have scope spans
    EXPECT_EQ(resource_spans.scope_spans().size(), 1);
    auto scope = resource_spans.scope_spans(0).scope();
    // Select the one with missing scope
    if (scope.name() == "")
    {
      // Version is also empty
      EXPECT_EQ(scope.version(), "");
    }
    else
    {
      // The other has a name and version
      EXPECT_EQ(scope.name(), "two");
      EXPECT_EQ(scope.version(), "2");
    }
  }
}

namespace
{
template <typename T>
struct EmptyArrayAttributeTest : public testing::Test
{
  using ElementType = T;
};
}  // namespace

using ArrayElementTypes =
    testing::Types<bool, double, nostd::string_view, int, int64_t, unsigned int, uint64_t>;
TYPED_TEST_SUITE(EmptyArrayAttributeTest, ArrayElementTypes);

// Test empty arrays.
TYPED_TEST(EmptyArrayAttributeTest, SetEmptyArrayAttribute)
{
  using ArrayElementType = typename TestFixture::ElementType;
  OtlpRecordable rec;

  nostd::span<const ArrayElementType> span = {};
  rec.SetAttribute("empty_arr_attr", span);

  EXPECT_TRUE(rec.span().attributes(0).value().has_array_value());
  EXPECT_TRUE(rec.span().attributes(0).value().array_value().values().empty());
}

/**
 * AttributeValue can contain different int types, such as int, int64_t,
 * unsigned int, and uint64_t. To avoid writing test cases for each, we can
 * use a template approach to test all int types.
 */
namespace
{
template <typename T>
struct IntAttributeTest : public testing::Test
{
  using IntParamType = T;
};
}  // namespace

using IntTypes = testing::Types<int, int64_t, unsigned int, uint64_t>;
TYPED_TEST_SUITE(IntAttributeTest, IntTypes);

TYPED_TEST(IntAttributeTest, SetIntSingleAttribute)
{
  using IntType = typename TestFixture::IntParamType;
  IntType i     = 2;
  common::AttributeValue int_val(i);

  OtlpRecordable rec;
  rec.SetAttribute("int_attr", int_val);
  EXPECT_EQ(rec.span().attributes(0).value().int_value(), nostd::get<IntType>(int_val));
}

TYPED_TEST(IntAttributeTest, SetIntArrayAttribute)
{
  using IntType = typename TestFixture::IntParamType;

  const int kArraySize        = 3;
  IntType int_arr[kArraySize] = {4, 5, 6};
  nostd::span<const IntType> int_span(int_arr);

  OtlpRecordable rec;
  rec.SetAttribute("int_arr_attr", int_span);

  for (int i = 0; i < kArraySize; i++)
  {
    EXPECT_EQ(rec.span().attributes(0).value().array_value().values(i).int_value(), int_span[i]);
  }
}

// Per OpenTelemetry spec, uint64_t attribute values exceeding INT64_MAX must be
// encoded as a decimal string rather than wrapping to a negative int64.
// https://opentelemetry.io/docs/specs/otel/common/attribute-type-mapping/#integer-values
TEST(OtlpRecordable, SetUint64OverflowAsStringPerSpec)
{
  const uint64_t overflow_val = static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) + 1U;
  common::AttributeValue val(overflow_val);
  OtlpRecordable rec;
  rec.SetAttribute("u64_overflow", val);
  EXPECT_EQ(rec.span().attributes(0).value().value_case(),
            opentelemetry::proto::common::v1::AnyValue::kStringValue);
  EXPECT_EQ(rec.span().attributes(0).value().string_value(), std::to_string(overflow_val));
}

TEST(OtlpRecordable, SetUint64BoundaryAsIntPerSpec)
{
  // INT64_MAX boundary still fits int_value (encoding split is val > INT64_MAX).
  const uint64_t boundary = static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
  common::AttributeValue val(boundary);
  OtlpRecordable rec;
  rec.SetAttribute("u64_boundary", val);
  EXPECT_EQ(rec.span().attributes(0).value().value_case(),
            opentelemetry::proto::common::v1::AnyValue::kIntValue);
  EXPECT_EQ(rec.span().attributes(0).value().int_value(), std::numeric_limits<int64_t>::max());
}

TEST(OtlpRecordable, SetUint64ArrayOverflowAsStringPerSpec)
{
  const uint64_t overflow_val = static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) + 1U;
  const uint64_t in_range_val = 42;
  const uint64_t arr[]        = {in_range_val, overflow_val};
  nostd::span<const uint64_t> arr_span(arr, 2);
  common::AttributeValue val(arr_span);
  OtlpRecordable rec;
  rec.SetAttribute("u64_arr_mixed", val);
  const auto &array_v = rec.span().attributes(0).value().array_value();
  ASSERT_EQ(array_v.values_size(), 2);
  EXPECT_EQ(array_v.values(0).value_case(), opentelemetry::proto::common::v1::AnyValue::kIntValue);
  EXPECT_EQ(array_v.values(0).int_value(), static_cast<int64_t>(in_range_val));
  EXPECT_EQ(array_v.values(1).value_case(),
            opentelemetry::proto::common::v1::AnyValue::kStringValue);
  EXPECT_EQ(array_v.values(1).string_value(), std::to_string(overflow_val));
}

// TODO: remove this test case once the deprecated otlp options span limit fields are removed.
TEST(OtlpRecordableTest, TestCollectionLimits)
{
  // Initialize recordable with strict limits:
  // Max Attributes: 2, Max Events: 2, Max Links: 2
  // Max Attributes Per Event: 1, Max Attributes Per Link: 1
  OtlpRecordable recordable(2, 2, 2, 1, 1);

  // Test Attribute Limits
  recordable.SetAttribute("attr1", 1);
  recordable.SetAttribute("attr2", 2);
  recordable.SetAttribute("attr3", 3);  // Should be dropped

  EXPECT_EQ(recordable.span().attributes_size(), 2);
  EXPECT_EQ(recordable.span().dropped_attributes_count(), 1);

  // Test Event Limits
  std::map<std::string, int> empty_map;
  common::KeyValueIterableView<std::map<std::string, int>> empty_attrs(empty_map);

  recordable.AddEvent("event1", std::chrono::system_clock::now(), empty_attrs);
  recordable.AddEvent("event2", std::chrono::system_clock::now(), empty_attrs);
  recordable.AddEvent("event3", std::chrono::system_clock::now(),
                      empty_attrs);  // Should be dropped

  EXPECT_EQ(recordable.span().events_size(), 2);
  EXPECT_EQ(recordable.span().dropped_events_count(), 1);

  // Test Per-Event Attribute Limits
  std::map<std::string, int> attr_map = {{"e_attr1", 1}, {"e_attr2", 2}};
  common::KeyValueIterableView<std::map<std::string, int>> event_attrs(attr_map);

  OtlpRecordable event_recordable(10, 10, 10, 1, 1);
  event_recordable.AddEvent("event_with_attrs", std::chrono::system_clock::now(), event_attrs);

  auto &event_list = event_recordable.span().events();
  ASSERT_EQ(event_list.size(), 1);
  // The event itself should have 1 attribute, and 1 dropped
  EXPECT_EQ(event_list[0].attributes_size(), 1);
  EXPECT_EQ(event_list[0].dropped_attributes_count(), 1);
}

// TODO: remove this test case once the deprecated otlp options span limit fields are removed.
TEST(OtlpRecordableTest, TestLinkLimits)
{
  // Limits: Max Links: 2, Max Attributes Per Link: 1
  OtlpRecordable recordable(10, 10, 2, 10, 1);

  // Dummy SpanContext for the links
  trace::SpanContext context = trace::SpanContext::GetInvalid();

  // Test Link Limits
  // Create an empty attribute map for the links
  std::map<std::string, int> empty_map;
  common::KeyValueIterableView<std::map<std::string, int>> empty_attrs(empty_map);

  recordable.AddLink(context, empty_attrs);
  recordable.AddLink(context, empty_attrs);
  recordable.AddLink(context, empty_attrs);  // Should be dropped (Max 2)

  EXPECT_EQ(recordable.span().links_size(), 2);
  EXPECT_EQ(recordable.span().dropped_links_count(), 1);

  // Test Per-Link Attribute Limits
  // Create a map with 2 attributes. Limit is 1
  std::map<std::string, int> attr_map = {{"l_attr1", 1}, {"l_attr2", 2}};
  common::KeyValueIterableView<std::map<std::string, int>> link_attrs(attr_map);

  // Create a new recordable for this sub-test
  OtlpRecordable link_recordable(10, 10, 10, 10, 1);
  link_recordable.AddLink(context, link_attrs);

  auto &link_list = link_recordable.span().links();
  ASSERT_EQ(link_list.size(), 1);
  // The link itself should have 1 attribute kept, 1 dropped
  EXPECT_EQ(link_list[0].attributes_size(), 1);
  EXPECT_EQ(link_list[0].dropped_attributes_count(), 1);
}

// Test PopulateRequest ignores a null request pointer
TEST(OtlpRecordable, PopulateRequestNullRequest)
{
  auto rec1      = std::unique_ptr<sdk::trace::Recordable>(std::make_unique<OtlpRecordable>());
  auto resource1 = resource::Resource::Create({{"service.name", "one"}});
  rec1->SetResource(resource1);

  std::vector<std::unique_ptr<sdk::trace::Recordable>> spans;
  spans.push_back(std::move(rec1));
  const nostd::span<std::unique_ptr<sdk::trace::Recordable>, 1> spans_span(spans.data(), 1);

  // Should not crash when request is null
  OtlpRecordableUtils::PopulateRequest(spans_span, nullptr);
}

// Test PopulateRequest deduplicates scope by value when pointer identities differ
TEST(OtlpRecordable, PopulateRequestSameScope)
{
  auto resource = resource::Resource::Create({{"service.name", "same"}});

  // Two independent InstrumentationScope objects with identical values
  auto inst_lib_a = trace_sdk::InstrumentationScope::Create("lib", "1.0");
  auto inst_lib_b = trace_sdk::InstrumentationScope::Create("lib", "1.0");

  auto rec1 = std::unique_ptr<sdk::trace::Recordable>(std::make_unique<OtlpRecordable>());
  rec1->SetResource(resource);
  rec1->SetInstrumentationScope(*inst_lib_a);

  auto rec2 = std::unique_ptr<sdk::trace::Recordable>(std::make_unique<OtlpRecordable>());
  rec2->SetResource(resource);
  rec2->SetInstrumentationScope(*inst_lib_b);

  proto::collector::trace::v1::ExportTraceServiceRequest req;
  std::vector<std::unique_ptr<sdk::trace::Recordable>> spans;
  spans.push_back(std::move(rec1));
  spans.push_back(std::move(rec2));
  const nostd::span<std::unique_ptr<sdk::trace::Recordable>, 2> spans_span(spans.data(), 2);
  OtlpRecordableUtils::PopulateRequest(spans_span, &req);

  // One resource, one scope (deduplicated by value), two spans
  ASSERT_EQ(req.resource_spans_size(), 1);
  ASSERT_EQ(req.resource_spans(0).scope_spans_size(), 1);
  EXPECT_EQ(req.resource_spans(0).scope_spans(0).spans_size(), 2);
  EXPECT_EQ(req.resource_spans(0).scope_spans(0).scope().name(), "lib");
}
// Test that setting an attribute with an existing key overwrites the value in place
// without creating a duplicate entry (spec: attribute keys MUST be unique).
TEST(OtlpRecordable, DISABLED_SetAttributeDeduplicatesKey)
{
  OtlpRecordable rec;
  rec.SetAttribute("key", common::AttributeValue{static_cast<int64_t>(1)});
  rec.SetAttribute("key", common::AttributeValue{static_cast<int64_t>(2)});

  const auto &proto_span = rec.span();
  // Only one attribute; the second call must overwrite, not append.
  ASSERT_EQ(proto_span.attributes_size(), 1);
  EXPECT_EQ(proto_span.attributes(0).key(), "key");
  EXPECT_EQ(proto_span.attributes(0).value().int_value(), 2);
}

// Test that updating a duplicate key does not consume an attribute slot or increment
// the dropped-attributes counter, even when the attribute limit is already reached.
TEST(OtlpRecordable, DISABLED_SetAttributeDeduplicateDoesNotIncrementDropped)
{
  // Limit to exactly one attribute so the slot is full after the first call.
  OtlpRecordable rec(/*max_attributes=*/1);
  rec.SetAttribute("duplicate_attribute", common::AttributeValue{static_cast<int64_t>(1)});
  rec.SetAttribute("duplicate_attribute", common::AttributeValue{static_cast<int64_t>(2)});

  const auto &proto_span = rec.span();
  ASSERT_EQ(proto_span.attributes_size(), 1);
  EXPECT_EQ(proto_span.attributes(0).value().int_value(), 2);
  EXPECT_EQ(proto_span.dropped_attributes_count(), 0u);
}

// Test that updating a duplicate key changes the type as well as the value.
TEST(OtlpRecordable, DISABLED_SetAttributeDeduplicateChangesType)
{
  OtlpRecordable rec;
  rec.SetAttribute("type_change_attribute", common::AttributeValue{static_cast<int64_t>(42)});
  rec.SetAttribute("type_change_attribute", common::AttributeValue{nostd::string_view("hello")});

  const auto &proto_span = rec.span();
  ASSERT_EQ(proto_span.attributes_size(), 1);
  EXPECT_EQ(proto_span.attributes(0).value().string_value(), "hello");
}

// Test that an empty key is rejected and not stored.
TEST(OtlpRecordable, SetAttributeEmptyKeyIsRejected)
{
  OtlpRecordable rec;
  rec.SetAttribute("", common::AttributeValue{static_cast<int64_t>(1)});

  const auto &proto_span = rec.span();
  EXPECT_EQ(proto_span.attributes_size(), 0);
}

TEST(OtlpRecordable, SpanLimits)
{
  OtlpRecordable data;
  opentelemetry::sdk::trace::SpanLimits limits;
  limits.attribute_count_limit        = 1;
  limits.attribute_value_length_limit = 2;
  limits.link_count_limit             = 1;
  limits.link_attribute_count_limit   = 1;
  limits.event_count_limit            = 1;
  limits.event_attribute_count_limit  = 1;

  constexpr const char *kKey1   = "one";
  constexpr const char *kKey2   = "two";
  constexpr const char *kValue1 = "1234";
  constexpr const char *kValue2 = "5678";

  std::map<std::string, std::string> attribute_collection{{kKey1, kValue1}, {kKey2, kValue2}};

  const auto &proto_span = data.span();

  data.SetSpanLimits(limits);

  // span attribute count and length limits
  data.SetAttribute(kKey1, kValue1);
  data.SetAttribute(kKey2, kValue2);

  EXPECT_EQ(proto_span.attributes_size(), 1);
  EXPECT_EQ(proto_span.dropped_attributes_count(), 1);
  EXPECT_EQ(proto_span.attributes(0).value().string_value(), "12");

  // event count and per-event attribute count limits
  data.AddEvent("event1", std::chrono::system_clock::now(),
                common::MakeAttributes(attribute_collection));
  data.AddEvent("event2", std::chrono::system_clock::now(),
                common::MakeAttributes(attribute_collection));

  ASSERT_EQ(proto_span.events_size(), 1);
  EXPECT_EQ(proto_span.dropped_events_count(), 1);
  const auto &event = proto_span.events(0);
  EXPECT_EQ(event.dropped_attributes_count(), 1);
  EXPECT_EQ(event.name(), "event1");
  const auto &event_attributes = event.attributes();
  EXPECT_EQ(event_attributes.size(), 1);
  EXPECT_EQ(event_attributes.at(0).value().string_value(), "12");

  // link count and per-link attribute count limits
  data.AddLink(trace_api::SpanContext(true, false), common::MakeAttributes(attribute_collection));
  data.AddLink(trace_api::SpanContext(true, false), common::MakeAttributes(attribute_collection));
  ASSERT_EQ(proto_span.links_size(), 1);
  EXPECT_EQ(proto_span.dropped_links_count(), 1);
  const auto &link = proto_span.links(0);
  EXPECT_EQ(link.dropped_attributes_count(), 1);
  const auto &link_attributes = link.attributes();
  EXPECT_EQ(link_attributes.size(), 1);
  EXPECT_EQ(link_attributes.at(0).value().string_value(), "12");
}

TEST(OtlpRecordable, SpanLimitsNoLimitDefault)
{
  constexpr std::uint32_t kMaxCount = 500;
  OtlpRecordable recordable;
  std::map<std::string, std::string> attributes;

  for (std::uint32_t i = 0; i < kMaxCount; ++i)
  {
    attributes["attribute_" + std::to_string(i)] = std::to_string(i);
  }

  for (std::uint32_t i = 0; i < kMaxCount; ++i)
  {
    recordable.SetAttribute("attribute_" + std::to_string(i), i);
    recordable.AddEvent("event_" + std::to_string(i), std::chrono::system_clock::now(),
                        common::MakeAttributes(attributes));
    recordable.AddLink(trace::SpanContext::GetInvalid(), common::MakeAttributes(attributes));
  }

  EXPECT_EQ(recordable.span().attributes_size(), kMaxCount);
  EXPECT_EQ(recordable.span().dropped_attributes_count(), 0u);
  EXPECT_EQ(recordable.span().events_size(), kMaxCount);
  EXPECT_EQ(recordable.span().dropped_events_count(), 0u);
  EXPECT_EQ(recordable.span().links_size(), kMaxCount);
  EXPECT_EQ(recordable.span().dropped_links_count(), 0u);
  EXPECT_EQ(recordable.span().events(0).dropped_attributes_count(), 0u);
  EXPECT_EQ(recordable.span().links(0).dropped_attributes_count(), 0u);
}

// TODO: remove this test case once the deprecated otlp options span limit fields are removed.
TEST(OtlpRecordable, SpanLimitsFieldsMerged)
{
  constexpr std::uint32_t kOtlpAttributeCount      = 2;
  constexpr std::uint32_t kOtlpEventCount          = 3;
  constexpr std::uint32_t kOtlpLinkCount           = 4;
  constexpr std::uint32_t kOtlpEventAttributeCount = 5;
  constexpr std::uint32_t kOtlpLinkAttributeCount  = 6;

  trace_sdk::SpanLimits more_restrictive_limits;
  more_restrictive_limits.attribute_count_limit        = 1;
  more_restrictive_limits.event_count_limit            = 2;
  more_restrictive_limits.link_count_limit             = 3;
  more_restrictive_limits.event_attribute_count_limit  = 4;
  more_restrictive_limits.link_attribute_count_limit   = 5;
  more_restrictive_limits.attribute_value_length_limit = 2;

  trace_sdk::SpanLimits less_restrictive_limits;
  less_restrictive_limits.attribute_count_limit        = 3;
  less_restrictive_limits.event_count_limit            = 4;
  less_restrictive_limits.link_count_limit             = 5;
  less_restrictive_limits.event_attribute_count_limit  = 6;
  less_restrictive_limits.link_attribute_count_limit   = 7;
  less_restrictive_limits.attribute_value_length_limit = 6;

  auto make_recordable =
      [&](const trace_sdk::SpanLimits &limits) -> std::unique_ptr<OtlpRecordable> {
    auto recordable =
        std::make_unique<OtlpRecordable>(kOtlpAttributeCount, kOtlpEventCount, kOtlpLinkCount,
                                         kOtlpEventAttributeCount, kOtlpLinkAttributeCount);
    recordable->SetSpanLimits(limits);
    return recordable;
  };

  auto make_attributes = []() -> std::map<std::string, int> {
    constexpr std::uint32_t kMaxCount = 10;
    std::map<std::string, int> attributes;
    for (std::uint32_t i = 0; i < kMaxCount; ++i)
    {
      attributes["attribute_" + std::to_string(i)] = static_cast<int>(i);
    }
    return attributes;
  };

  const std::map<std::string, int> empty_attributes;
  const auto event_time = std::chrono::system_clock::time_point{std::chrono::seconds{1000000000}};

  // attribute_count_limit: config limits are more restrictive than the deprecated otlp options.
  {
    auto recordable       = make_recordable(more_restrictive_limits);
    const auto attributes = make_attributes();
    for (const auto &attr : attributes)
    {
      recordable->SetAttribute(attr.first, attr.second);
    }
    EXPECT_EQ(recordable->span().attributes_size(),
              static_cast<int>(more_restrictive_limits.attribute_count_limit));
    EXPECT_EQ(recordable->span().dropped_attributes_count(),
              attributes.size() - more_restrictive_limits.attribute_count_limit);
  }
  // attribute_count_limit: config limits are less restrictive than the deprecated otlp options.
  {
    auto recordable       = make_recordable(less_restrictive_limits);
    const auto attributes = make_attributes();
    for (const auto &attr : attributes)
    {
      recordable->SetAttribute(attr.first, attr.second);
    }
    EXPECT_EQ(recordable->span().attributes_size(), static_cast<int>(kOtlpAttributeCount));
    EXPECT_EQ(recordable->span().dropped_attributes_count(),
              attributes.size() - kOtlpAttributeCount);
  }

  // attribute_value_length_limit: config limits are more restrictive than the deprecated otlp
  // options.
  {
    auto recordable = make_recordable(more_restrictive_limits);
    recordable->SetAttribute("value", nostd::string_view("abcdefghij"));
    EXPECT_EQ(recordable->span().attributes(0).value().string_value().size(),
              more_restrictive_limits.attribute_value_length_limit);
  }
  // attribute_value_length_limit: config limits are less restrictive than the deprecated otlp
  // options.
  {
    auto recordable = make_recordable(less_restrictive_limits);
    recordable->SetAttribute("value", nostd::string_view("abcdefghij"));
    EXPECT_EQ(recordable->span().attributes(0).value().string_value().size(),
              less_restrictive_limits.attribute_value_length_limit);
  }

  // event_count_limit: config limits are more restrictive than the deprecated otlp options.
  {
    auto recordable = make_recordable(more_restrictive_limits);
    recordable->AddEvent("event_one", event_time, common::MakeAttributes(empty_attributes));
    recordable->AddEvent("event_two", event_time, common::MakeAttributes(empty_attributes));
    recordable->AddEvent("event_three", event_time, common::MakeAttributes(empty_attributes));
    EXPECT_EQ(recordable->span().events_size(),
              static_cast<int>(more_restrictive_limits.event_count_limit));
    EXPECT_EQ(recordable->span().dropped_events_count(), 1u);
  }
  // event_count_limit: config limits are less restrictive than the deprecated otlp options.
  {
    auto recordable = make_recordable(less_restrictive_limits);
    recordable->AddEvent("event_one", event_time, common::MakeAttributes(empty_attributes));
    recordable->AddEvent("event_two", event_time, common::MakeAttributes(empty_attributes));
    recordable->AddEvent("event_three", event_time, common::MakeAttributes(empty_attributes));
    recordable->AddEvent("event_four", event_time, common::MakeAttributes(empty_attributes));
    EXPECT_EQ(recordable->span().events_size(), static_cast<int>(kOtlpEventCount));
    EXPECT_EQ(recordable->span().dropped_events_count(), 1u);
  }

  // link_count_limit: config limits are more restrictive than the deprecated otlp options.
  {
    auto recordable = make_recordable(more_restrictive_limits);
    for (std::uint32_t i = 0; i < kOtlpLinkCount; ++i)
    {
      recordable->AddLink(trace::SpanContext::GetInvalid(),
                          common::MakeAttributes(empty_attributes));
    }
    EXPECT_EQ(recordable->span().links_size(),
              static_cast<int>(more_restrictive_limits.link_count_limit));
    EXPECT_EQ(recordable->span().dropped_links_count(), 1u);
  }
  // link_count_limit: config limits are less restrictive than the deprecated otlp options.
  {
    auto recordable = make_recordable(less_restrictive_limits);
    for (std::uint32_t i = 0; i < less_restrictive_limits.link_count_limit; ++i)
    {
      recordable->AddLink(trace::SpanContext::GetInvalid(),
                          common::MakeAttributes(empty_attributes));
    }
    EXPECT_EQ(recordable->span().links_size(), static_cast<int>(kOtlpLinkCount));
    EXPECT_EQ(recordable->span().dropped_links_count(), 1u);
  }

  // event_attribute_count_limit: config limits are more restrictive than the deprecated otlp
  // options.
  {
    auto recordable       = make_recordable(more_restrictive_limits);
    const auto attributes = make_attributes();
    recordable->AddEvent("test_event", event_time, common::MakeAttributes(attributes));
    EXPECT_EQ(recordable->span().events(0).attributes_size(),
              static_cast<int>(more_restrictive_limits.event_attribute_count_limit));
    EXPECT_EQ(recordable->span().events(0).dropped_attributes_count(),
              attributes.size() - more_restrictive_limits.event_attribute_count_limit);
  }
  // event_attribute_count_limit: config limits are less restrictive than the deprecated otlp
  // options.
  {
    auto recordable       = make_recordable(less_restrictive_limits);
    const auto attributes = make_attributes();
    recordable->AddEvent("test_event", event_time, common::MakeAttributes(attributes));
    EXPECT_EQ(recordable->span().events(0).attributes_size(),
              static_cast<int>(kOtlpEventAttributeCount));
    EXPECT_EQ(recordable->span().events(0).dropped_attributes_count(),
              attributes.size() - kOtlpEventAttributeCount);
  }

  // link_attribute_count_limit: config limits are more restrictive than the deprecated otlp
  // options.
  {
    auto recordable       = make_recordable(more_restrictive_limits);
    const auto attributes = make_attributes();
    recordable->AddLink(trace::SpanContext::GetInvalid(), common::MakeAttributes(attributes));
    EXPECT_EQ(recordable->span().links(0).attributes_size(),
              static_cast<int>(more_restrictive_limits.link_attribute_count_limit));
    EXPECT_EQ(recordable->span().links(0).dropped_attributes_count(),
              attributes.size() - more_restrictive_limits.link_attribute_count_limit);
  }
  // link_attribute_count_limit: config limits are less restrictive than the deprecated otlp
  // options.
  {
    auto recordable       = make_recordable(less_restrictive_limits);
    const auto attributes = make_attributes();
    recordable->AddLink(trace::SpanContext::GetInvalid(), common::MakeAttributes(attributes));
    EXPECT_EQ(recordable->span().links(0).attributes_size(),
              static_cast<int>(kOtlpLinkAttributeCount));
    EXPECT_EQ(recordable->span().links(0).dropped_attributes_count(),
              attributes.size() - kOtlpLinkAttributeCount);
  }
}

}  // namespace otlp
}  // namespace exporter
OPENTELEMETRY_END_NAMESPACE
