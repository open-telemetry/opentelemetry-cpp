// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>
#include <atomic>
#include <chrono>
#include <cstddef>  // IWYU pragma: keep
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <unordered_map>
#include <utility>

#include "opentelemetry/exporters/otlp/otlp_http_client.h"
#include "opentelemetry/exporters/otlp/otlp_http_exporter_options.h"
#include "opentelemetry/ext/http/client/http_client.h"
#include "opentelemetry/nostd/string_view.h"
#include "opentelemetry/nostd/variant.h"
#include "opentelemetry/sdk/common/exporter_utils.h"
#include "opentelemetry/sdk/common/thread_instrumentation.h"
#include "opentelemetry/test_common/ext/http/client/nosend/http_client_nosend.h"
#include "opentelemetry/version.h"

// clang-format off
#include "opentelemetry/exporters/otlp/protobuf_include_prefix.h"  // IWYU pragma: keep
#include <google/protobuf/arena.h>
#include <google/protobuf/message.h>
#include "opentelemetry/proto/collector/trace/v1/trace_service.pb.h"
#include "opentelemetry/exporters/otlp/protobuf_include_suffix.h"  // IWYU pragma: keep
// clang-format on

#if OPENTELEMETRY_HAVE_EXCEPTIONS
namespace
{
// Allocations this thread may still make before one throws; negative disables the failure.
thread_local std::int64_t allocations_before_failure = -1;
thread_local bool allocation_failed                  = false;
}  // namespace

// Keep allocation injection in this dedicated test executable.
// Keep the malloc/free implementations out of line to avoid GCC mismatch warnings.
#  if defined(__GNUC__) && !defined(__clang__)
[[gnu::noinline]]
#  endif
void *operator new(std::size_t size)
{
  if (allocations_before_failure >= 0 && allocations_before_failure-- == 0)
  {
    allocation_failed = true;
    throw std::bad_alloc();
  }
  if (void *result = std::malloc(size == 0 ? 1 : size))  // NOLINT(cppcoreguidelines-no-malloc)
  {
    return result;
  }
  throw std::bad_alloc();
}

void *operator new[](std::size_t size)
{
  return ::operator new(size);
}
#  if defined(__GNUC__) && !defined(__clang__)
[[gnu::noinline]]
#  endif
void operator delete(void *ptr) noexcept
{
  std::free(ptr);  // NOLINT(cppcoreguidelines-no-malloc)
}
void operator delete[](void *ptr) noexcept
{
  ::operator delete(ptr);
}
void operator delete(void *ptr, std::size_t) noexcept
{
  ::operator delete(ptr);
}
void operator delete[](void *ptr, std::size_t) noexcept
{
  ::operator delete(ptr);
}
void *operator new(std::size_t size, const std::nothrow_t &) noexcept
{
  try
  {
    return ::operator new(size);
  }
  catch (const std::bad_alloc &)
  {
    return nullptr;
  }
}
void *operator new[](std::size_t size, const std::nothrow_t &tag) noexcept
{
  return ::operator new(size, tag);
}
void operator delete(void *ptr, const std::nothrow_t &) noexcept
{
  ::operator delete(ptr);
}
void operator delete[](void *ptr, const std::nothrow_t &) noexcept
{
  ::operator delete(ptr);
}

OPENTELEMETRY_BEGIN_NAMESPACE
namespace exporter
{
namespace otlp
{
namespace http_client = opentelemetry::ext::http::client;
namespace nosend      = opentelemetry::ext::http::client::nosend;
namespace trace_proto = opentelemetry::proto::collector::trace::v1;

class OtlpHttpClientTestPeer
{
public:
  using SessionResult = nostd::variant<sdk::common::ExportResult, OtlpHttpClient::HttpSessionData>;

  static SessionResult CreateSession(
      OtlpHttpClient &client,
      const google::protobuf::Message &message,
      std::unique_ptr<google::protobuf::Arena> &&arena,
      google::protobuf::Message *response,
      std::function<bool(sdk::common::ExportResult, google::protobuf::Message *)> &&callback)
  {
    return client.createSession(message, std::move(arena), response, std::move(callback));
  }

  static bool HasSessionData(SessionResult &session)
  {
    return nullptr != nostd::get_if<OtlpHttpClient::HttpSessionData>(&session);
  }

  static void AddSession(OtlpHttpClient &client, SessionResult &session)
  {
    client.addSession(std::move(*nostd::get_if<OtlpHttpClient::HttpSessionData>(&session)));
  }

  static bool HasRunningSessions(OtlpHttpClient &client)
  {
    std::lock_guard<std::recursive_mutex> guard{client.session_manager_lock_};
    return !client.running_sessions_.empty() || !client.running_session_data_.empty();
  }
};

namespace
{
class CountingSession : public http_client::Session
{
public:
  std::shared_ptr<http_client::Request> CreateRequest() noexcept override
  {
    return std::make_shared<nosend::Request>();
  }

  void SendRequest(std::shared_ptr<http_client::EventHandler> handler) noexcept override
  {
    // Only the bookkeeping before the send is under test.
    allocations_before_failure = -1;
    ++sent;
    handler_ = std::move(handler);
  }

  bool CancelSession() noexcept override { return true; }

  bool FinishSession() noexcept override
  {
    ++finished;
    return true;
  }

  bool IsSessionActive() noexcept override { return false; }

  std::atomic<int> sent{0};
  std::atomic<int> finished{0};
  std::shared_ptr<http_client::EventHandler> handler_;
};

class CountingHttpClient : public http_client::HttpClient
{
public:
  std::shared_ptr<http_client::Session> CreateSession(nostd::string_view) noexcept override
  {
    return session_;
  }

  bool CancelAllSessions() noexcept override { return true; }

  bool FinishAllSessions() noexcept override { return true; }

  void SetMaxSessionsPerConnection(std::size_t) noexcept override {}

  std::shared_ptr<CountingSession> session_ = std::make_shared<CountingSession>();
};

OtlpHttpClientOptions MakeOptions()
{
  std::shared_ptr<sdk::common::ThreadInstrumentation> not_instrumented;
  OtlpHttpExporterOptions options;
  return OtlpHttpClientOptions(
      options.url, false, "", "", "", "", "", "", "", "", "", "", options.content_type,
      options.json_bytes_mapping, options.compression, options.use_json_name, false,
      std::chrono::seconds{1}, options.http_headers, 0U, std::chrono::duration<float>::zero(),
      std::chrono::duration<float>::zero(), 0.0f, not_instrumented);
}

// Fails each allocation addSession makes in turn. Each must report one failure, keep the
// response alive for the callback, skip the send, and leave no running session behind.
TEST(OtlpHttpClientAllocationFailure, AddSessionReportsFailure)
{
  std::int64_t failures = 0;
  for (std::int64_t allocation = 0;; ++allocation)
  {
    SCOPED_TRACE(allocation);
    auto http_client = std::make_shared<CountingHttpClient>();
    OtlpHttpClient client(MakeOptions(), http_client);

    auto arena = std::make_unique<google::protobuf::Arena>();
    auto *request =
        google::protobuf::Arena::Create<trace_proto::ExportTraceServiceRequest>(arena.get());
    auto *response =
        google::protobuf::Arena::Create<trace_proto::ExportTraceServiceResponse>(arena.get());
    auto calls   = std::make_shared<int>(0);
    auto result  = std::make_shared<sdk::common::ExportResult>(sdk::common::ExportResult::kSuccess);
    auto session = OtlpHttpClientTestPeer::CreateSession(
        client, *request, std::move(arena), response,
        [calls, result, response](sdk::common::ExportResult outcome,
                                  google::protobuf::Message *received) {
          ++*calls;
          *result = outcome;
          EXPECT_EQ(response, received);
          // Reads the arena-owned response, which must still be alive here.
          EXPECT_EQ(0U, received->ByteSizeLong());
          return true;
        });
    ASSERT_TRUE(OtlpHttpClientTestPeer::HasSessionData(session));

    allocation_failed          = false;
    allocations_before_failure = allocation;
    OtlpHttpClientTestPeer::AddSession(client, session);
    allocations_before_failure = -1;

    if (!allocation_failed)
    {
      EXPECT_EQ(1, http_client->session_->sent.load());
      // End the sent request so the client does not wait for it on destruction.
      http_client->session_->handler_->OnEvent(http_client::SessionState::Cancelled, "");
      break;
    }

    ++failures;
    EXPECT_EQ(0, http_client->session_->sent.load());
    EXPECT_EQ(1, http_client->session_->finished.load());
    EXPECT_EQ(1, *calls);
    EXPECT_EQ(sdk::common::ExportResult::kFailure, *result);
    EXPECT_FALSE(OtlpHttpClientTestPeer::HasRunningSessions(client));
    EXPECT_TRUE(client.ForceFlush(std::chrono::milliseconds{100}));
  }
  EXPECT_GT(failures, 0);
}
}  // namespace
}  // namespace otlp
}  // namespace exporter
OPENTELEMETRY_END_NAMESPACE
#endif  // OPENTELEMETRY_HAVE_EXCEPTIONS
