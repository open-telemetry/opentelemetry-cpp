// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include <curl/curl.h>
#include <curl/curlver.h>
#include "gtest/gtest.h"

#include <ratio>
#include "gmock/gmock.h"
#ifdef _WIN32
#  include <windows.h>
#else
#  include <ctime>
#endif

#ifdef ENABLE_OTLP_COMPRESSION_PREVIEW
#  include <numeric>
#endif  // ENABLE_OTLP_COMPRESSION_PREVIEW

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

#include "opentelemetry/ext//http/client/curl/http_client_curl.h"
#include "opentelemetry/ext/http/client/curl/http_client_factory_curl.h"
#include "opentelemetry/ext/http/client/curl/http_operation_curl.h"
#include "opentelemetry/ext/http/client/http_client.h"
#include "opentelemetry/ext/http/server/http_server.h"
#include "opentelemetry/nostd/function_ref.h"
#include "opentelemetry/nostd/string_view.h"
#include "opentelemetry/version.h"

#ifdef ENABLE_THREAD_INSTRUMENTATION_PREVIEW
#  include "opentelemetry/sdk/common/thread_instrumentation.h"
#endif  // ENABLE_THREAD_INSTRUMENTATION_PREVIEW

constexpr int HTTP_PORT{19000};

namespace curl        = opentelemetry::ext::http::client::curl;
namespace http_client = opentelemetry::ext::http::client;
namespace nostd       = opentelemetry::nostd;

OPENTELEMETRY_BEGIN_NAMESPACE
namespace ext
{
namespace http
{
namespace client
{
namespace curl
{
// resetMultiHandle only runs when curl_multi_perform fails, which a test cannot provoke, so
// the case below reaches it directly. See #4389.
class HttpClientTestPeer
{
public:
  static void ResetMultiHandle(HttpClient &client) { client.resetMultiHandle(); }

  static bool HasBackgroundThread(HttpClient &client)
  {
    std::lock_guard<std::mutex> lock(client.background_thread_m_);
    return client.background_thread_ != nullptr;
  }

  static bool HasPendingAddSession(HttpClient &client)
  {
    std::lock_guard<std::recursive_mutex> lock(client.session_ids_m_);
    return !client.pending_to_add_session_ids_.empty();
  }

  static void SetShutdown(HttpClient &client, bool value)
  {
    std::lock_guard<std::mutex> lock(client.background_thread_m_);
    client.is_shutdown_.store(value, std::memory_order_release);
  }

  static bool IsShutdown(HttpClient &client)
  {
    return client.is_shutdown_.load(std::memory_order_acquire);
  }
};

class HttpOperationTestPeer
{
public:
  static int Seek(HttpOperation &operation, curl_off_t offset, int origin)
  {
    return HttpOperation::SeekCallback(&operation, offset, origin);
  }

  static int SeekNullUserData(curl_off_t offset, int origin)
  {
    return HttpOperation::SeekCallback(nullptr, offset, origin);
  }

  static size_t ReadCursor(const HttpOperation &operation) { return operation.request_nwrite_; }

  static bool HasCurlResources(const HttpOperation &operation)
  {
    return operation.curl_resource_.easy_handle != nullptr ||
           operation.curl_resource_.headers_chunk != nullptr;
  }

  static void SetReadCursor(HttpOperation &operation, size_t value)
  {
    operation.request_nwrite_ = value;
  }
};
}  // namespace curl
}  // namespace client
}  // namespace http
}  // namespace ext
OPENTELEMETRY_END_NAMESPACE

namespace
{

class CustomEventHandler : public http_client::EventHandler
{
public:
  void OnResponse(http_client::Response & /* response */) noexcept override
  {
    got_response_.store(true, std::memory_order_release);
  }
  void OnEvent(http_client::SessionState state, nostd::string_view /* reason */) noexcept override
  {
    switch (state)
    {
      case http_client::SessionState::ConnectFailed:
      case http_client::SessionState::SendFailed: {
        is_called_.store(true, std::memory_order_release);
        break;
      }
      default:
        break;
    }
  }

  CustomEventHandler() : is_called_(false), got_response_(false) {}

  std::atomic<bool> is_called_;
  std::atomic<bool> got_response_;
};

// Counts the terminal notifications one request produces. Set cancel_at_response_ to cancel from
// inside the Response event, which is the one moment both arms of the completion callback are
// eligible: DispatchEvent notifies the handler before it stores the new state, and the callback
// runs after both, so it sees an aborted operation that also has a response.
class ReentrantSendHandler : public CustomEventHandler
{
public:
  void OnResponse(http_client::Response & /* response */) noexcept override
  {
    got_response_.store(true, std::memory_order_release);

    if (session_ != nullptr && !resent_.exchange(true, std::memory_order_acq_rel))
    {
      auto again = session_->CreateRequest();
      again->SetUri("get/");
      session_->SendRequest(self_.lock());
    }
  }

  void OnEvent(http_client::SessionState state, nostd::string_view /* reason */) noexcept override
  {
    if (state == http_client::SessionState::CreateFailed)
    {
      create_failed_.fetch_add(1, std::memory_order_release);
    }
  }

  http_client::Session *session_ = nullptr;
  std::weak_ptr<ReentrantSendHandler> self_;
  std::atomic<int> create_failed_{0};

private:
  std::atomic<bool> resent_{false};
};

class TerminalCountingHandler : public CustomEventHandler
{
public:
  void OnResponse(http_client::Response & /* response */) noexcept override
  {
    terminal_count_.fetch_add(1, std::memory_order_release);
    got_response_.store(true, std::memory_order_release);
  }

  void OnEvent(http_client::SessionState state, nostd::string_view reason) noexcept override
  {
    if (state == http_client::SessionState::Cancelled)
    {
      terminal_count_.fetch_add(1, std::memory_order_release);
      // Cleanup dispatches its own Cancelled carrying a curl message, and GetCurlErrorMessage
      // never yields an empty one, so an empty reason is the completion callback and only it.
      if (reason.empty())
      {
        cancelled_from_callback_.fetch_add(1, std::memory_order_release);
      }
    }

    if (state == http_client::SessionState::ConnectFailed ||
        state == http_client::SessionState::SendFailed)
    {
      terminal_count_.fetch_add(1, std::memory_order_release);
    }

    if (state == cancel_at_ && cancel_target_ != nullptr)
    {
      auto *session   = cancel_target_;
      cancel_target_  = nullptr;
      cancelled_from_ = std::this_thread::get_id();
      session->CancelSession();
    }
  }

  // cancel_at_ picks the event to cancel from and cancelled_from_ records the thread it ran
  // on, so a case can pin which side of the client it covers.
  http_client::Session *cancel_target_ = nullptr;
  http_client::SessionState cancel_at_ = http_client::SessionState::Response;
  std::thread::id cancelled_from_{};
  std::atomic<int> terminal_count_{0};
  std::atomic<int> cancelled_from_callback_{0};
};

class GetEventHandler : public CustomEventHandler
{
public:
  void OnResponse(http_client::Response &response) noexcept override
  {
    ASSERT_EQ(200, response.GetStatusCode());
    ASSERT_EQ(response.GetBody().size(), 0);
    is_called_.store(true, std::memory_order_release);
    got_response_.store(true, std::memory_order_release);
  }
};

class PostEventHandler : public CustomEventHandler
{
public:
  void OnResponse(http_client::Response &response) noexcept override
  {
    ASSERT_EQ(200, response.GetStatusCode());
    std::string body(response.GetBody().begin(), response.GetBody().end());
    ASSERT_EQ(body, "{'k1':'v1', 'k2':'v2', 'k3':'v3'}");
    is_called_.store(true, std::memory_order_release);
    got_response_.store(true, std::memory_order_release);
  }
};

class FinishInCallbackHandler : public CustomEventHandler
{
public:
  FinishInCallbackHandler(std::shared_ptr<http_client::Session> session)
      : session_(std::move(session))
  {}

  void OnResponse(http_client::Response &response) noexcept override
  {
    ASSERT_EQ(200, response.GetStatusCode());
    ASSERT_EQ(response.GetBody().size(), 0);
    is_called_.store(true, std::memory_order_release);
    got_response_.store(true, std::memory_order_release);

    if (session_)
    {
      session_->FinishSession();
      session_.reset();
    }
  }

private:
  std::shared_ptr<http_client::Session> session_;
};

class RetryEventHandler : public CustomEventHandler
{
public:
  void OnResponse(http_client::Response &response) noexcept override
  {
    ASSERT_EQ(429, response.GetStatusCode());
    ASSERT_EQ(response.GetBody().size(), 0);
    is_called_.store(true, std::memory_order_release);
    got_response_.store(true, std::memory_order_release);
  }
};

class RetryDeadlineEventHandler : public RetryEventHandler
{
public:
  void OnEvent(http_client::SessionState state, nostd::string_view reason) noexcept override
  {
    CustomEventHandler::OnEvent(state, reason);
    if (state == http_client::SessionState::Response && operation_ != nullptr)
    {
      ++response_event_count_;
      retry_time_during_response_ = operation_->NextRetryTime();
    }
  }

  curl::HttpOperation *operation_{nullptr};
  int response_event_count_{0};
  std::chrono::system_clock::time_point retry_time_during_response_{};
};

class BasicCurlHttpTests : public ::testing::Test, public HTTP_SERVER_NS::HttpRequestCallback
{
protected:
  HTTP_SERVER_NS::HttpServer server_;
  std::string server_address_;
  std::atomic<bool> is_setup_{false};
  std::atomic<bool> is_running_{false};
  std::vector<HTTP_SERVER_NS::HttpRequest> received_requests_;
  std::atomic<unsigned> close_requests_{0};
  std::mutex cv_mtx_requests;
  std::mutex mtx_requests;
  std::condition_variable cv_got_events;
  std::mutex cv_m;

public:
  BasicCurlHttpTests() : is_setup_(false), is_running_(false) {}

protected:
  void SetUp() override
  {
    if (is_setup_.exchange(true))
    {
      return;
    }
    int port = server_.addListeningPort(HTTP_PORT);
    std::ostringstream os;
    os << "localhost:" << port;
    server_address_ = "http://" + os.str() + "/simple/";
    server_.setServerName(os.str());
    server_.setKeepalive(false);
    server_.addHandler("/simple/", *this);
    server_.addHandler("/get/", *this);
    server_.addHandler("/post/", *this);
    server_.addHandler("/retry/", *this);
    server_.addHandler("/retry-after/", *this);
    server_.addHandler("/retry-after-invalid/", *this);
    server_.addHandler("/close/", *this);
    server_.start();
    is_running_ = true;
  }

  void TearDown() override
  {
    if (!is_setup_.exchange(false))
      return;
    server_.stop();
    is_running_ = false;
  }

public:
  int onHttpRequest(HTTP_SERVER_NS::HttpRequest const &request,
                    HTTP_SERVER_NS::HttpResponse &response) override
  {
    int response_status = 404;
    if (request.uri == "/get/")
    {
      std::unique_lock<std::mutex> lk1(mtx_requests);
      received_requests_.push_back(request);
      response.headers["Content-Type"] = "text/plain";
      response_status                  = 200;
    }
    else if (request.uri == "/post/")
    {
      std::unique_lock<std::mutex> lk1(mtx_requests);
      received_requests_.push_back(request);
      response.headers["Content-Type"] = "application/json";
      response.body                    = "{'k1':'v1', 'k2':'v2', 'k3':'v3'}";
      response_status                  = 200;
    }
    else if (request.uri == "/retry/" || request.uri == "/retry-after/" ||
             request.uri == "/retry-after-invalid/")
    {
      std::unique_lock<std::mutex> lk1(mtx_requests);
      received_requests_.push_back(request);
      response.headers["Content-Type"] = "text/plain";
      if (request.uri == "/retry-after/")
      {
        response.headers["Retry-After"] = "2";
      }
      else if (request.uri == "/retry-after-invalid/")
      {
        response.headers["Retry-After"] = "invalid";
      }
      response_status = 429;
    }
    else if (request.uri == "/retry-after/")
    {
      std::unique_lock<std::mutex> lk1(mtx_requests);
      received_requests_.push_back(request);
      response.headers["Content-Type"] = "text/plain";
      response.headers["Retry-After"]  = "30";
      response_status                  = 429;
    }
    else if (request.uri == "/close/")
    {
      // -1 is the documented way for a handler to ask the server to terminate the
      // connection immediately without sending a response.
      close_requests_.fetch_add(1, std::memory_order_relaxed);
      response_status = -1;
    }

    cv_got_events.notify_one();

    return response_status;
  }

  bool waitForRequests(unsigned timeOutSec, unsigned expected_count = 1)
  {
    std::unique_lock<std::mutex> lk(cv_mtx_requests);
    if (cv_got_events.wait_for(lk, std::chrono::milliseconds(1000 * timeOutSec), [&] {
          std::unique_lock<std::mutex> lk1(mtx_requests);
          return received_requests_.size() >= expected_count;
        }))
    {
      return true;
    }
    return false;
  }
};

class DISABLED_BasicCurlHttpTests : public BasicCurlHttpTests
{};

TEST_F(BasicCurlHttpTests, DoNothing) {}

TEST_F(BasicCurlHttpTests, CopiesHeadersDuringConstruction)
{
  const http_client::HttpSslOptions ssl_options;
  const http_client::Body body;
  const auto compression = http_client::Compression::kNone;
  curl::HttpOperation operation(http_client::Method::Get, "http://127.0.0.1:19000/get/",
                                ssl_options, nullptr, {{"X-Temporary", "value"}}, body,
                                compression);
  EXPECT_EQ(operation.Send(), CURLE_OK);
  EXPECT_EQ(operation.GetSessionState(), http_client::SessionState::Response);
}

TEST_F(BasicCurlHttpTests, RejectedAsyncHeadersReleaseCurlResources)
{
  curl::HttpClient client;
  auto session = client.CreateSession("http://127.0.0.1:19000");
  auto handler = std::make_shared<CustomEventHandler>();
  const http_client::HttpSslOptions ssl_options;
  const http_client::Headers headers = {{"baggage", "k=v;a\r\nX-Injected: 1"}};
  const http_client::Body body;
  const auto compression = http_client::Compression::kNone;
  curl::HttpOperation operation(http_client::Method::Get, "http://127.0.0.1:19000/get/",
                                ssl_options, handler.get(), headers, body, compression);
  EXPECT_EQ(operation.SendAsync(static_cast<curl::Session *>(session.get()),
                                [](curl::HttpOperation &) {}),
            CURLE_BAD_FUNCTION_ARGUMENT);
  operation.Finish();
  operation.Cleanup();
  EXPECT_FALSE(curl::HttpOperationTestPeer::HasCurlResources(operation));
}

TEST_F(BasicCurlHttpTests, RejectUnsafeHeadersBeforeSyncOrAsyncTransfer)
{
  const std::vector<std::pair<std::string, std::string>> invalid = {
      {"baggage", "k=v;a\r\nX-Injected: 1"},
      {"baggage", "k=v;a\r\n\r\nGET /smuggled HTTP/1.1\r\nHost: localhost"},
      {"name", "value\r"},
      {"name", "value\n"},
      {"name", std::string("a\0b", 3)},
      {"name", "value\x7f"},
      {"name", "value\x01"},
      {"bad\r\nname", "value"},
      {std::string("bad\0name", 8), "value"},
      {"bad:name", "value"},
      {"bad name", "value"},
      {"", "value"}};
  curl::HttpClientSync sync;
  curl::HttpClient async;
  for (const auto &header : invalid)
  {
    SCOPED_TRACE(header.first);
    http_client::Headers headers = {{"valid", "value"}, header};
    auto result                  = sync.GetNoSsl("http://127.0.0.1:19000/get/", headers);
    EXPECT_FALSE(result);
    EXPECT_EQ(result.GetSessionState(), http_client::SessionState::ConnectFailed);

    auto session = async.CreateSession("http://127.0.0.1:19000");
    auto request = session->CreateRequest();
    request->SetUri("get/");
    request->AddHeader(header.first, header.second);
    auto handler = std::make_shared<CustomEventHandler>();
    session->SendRequest(handler);
    EXPECT_FALSE(session->IsSessionActive());
    EXPECT_TRUE(handler->is_called_.load());
    EXPECT_FALSE(handler->got_response_.load());
    session->FinishSession();
  }
  async.FinishAllSessions();
  {
    std::lock_guard<std::mutex> lock(mtx_requests);
    EXPECT_TRUE(received_requests_.empty());
  }
  // A rejected request must not poison subsequent requests on the client.
  EXPECT_TRUE(sync.GetNoSsl("http://127.0.0.1:19000/get/",
                            {{"X-Valid", "value\twith space"}, {"X-Empty", ""}}));
}

TEST_F(BasicCurlHttpTests, PreserveHighBytesInHeaderValues)
{
  std::string value = "prefix";
  for (unsigned int byte = 0x80; byte <= 0xff; ++byte)
  {
    value.push_back(static_cast<char>(byte));
  }
  value += "suffix";
  curl::HttpClientSync sync;
  EXPECT_TRUE(sync.GetNoSsl("http://127.0.0.1:19000/get/", {{"x-high-bytes", value}}));

  curl::HttpClient async;
  auto session = async.CreateSession("http://127.0.0.1:19000");
  auto request = session->CreateRequest();
  request->SetUri("get/");
  request->AddHeader("x-high-bytes", value);
  auto handler = std::make_shared<CustomEventHandler>();
  session->SendRequest(handler);
  session->FinishSession();
  EXPECT_TRUE(handler->got_response_.load());

  std::lock_guard<std::mutex> lock(mtx_requests);
  ASSERT_EQ(received_requests_.size(), 2);
  for (const auto &received : received_requests_)
  {
    const auto header = received.headers.find("X-High-Bytes");
    ASSERT_NE(header, received.headers.end());
    EXPECT_EQ(header->second, value);
  }
}

TEST_F(BasicCurlHttpTests, HttpRequest)
{
  curl::Request req;
  const char *b           = "test-data";
  http_client::Body body  = {b, b + std::strlen(b)};
  http_client::Body body1 = body;
  req.SetBody(body);
  ASSERT_EQ(req.body_, body1);
  req.AddHeader("name1", "value1");
  req.AddHeader("name2", "value2");
  ASSERT_TRUE(req.headers_.find("name1")->second == "value1");
  ASSERT_TRUE(req.headers_.find("name2")->second == "value2");

  req.ReplaceHeader("name1", "value3");
  ASSERT_EQ(req.headers_.find("name1")->second, "value3");

  req.SetTimeoutMs(std::chrono::duration<int>(2000));
  ASSERT_EQ(req.timeout_ms_, std::chrono::duration<int>(2000));
}

TEST_F(BasicCurlHttpTests, HttpResponse)
{
  curl::Response res;
  http_client::Headers m1 = {
      {"name1", "value1_1"}, {"name1", "value1_2"}, {"name2", "value3"}, {"name3", "value3"}};
  res.headers_ = m1;

  const char *b          = "test-data";
  http_client::Body body = {b, b + std::strlen(b)};
  int count              = 0;
  res.ForEachHeader("name1", [&count](nostd::string_view name, nostd::string_view value) {
    if (name != "name1")
      return false;
    if (value != "value1_1" && value != "value1_2")
      return false;
    count++;
    return true;
  });
  ASSERT_EQ(count, 2);
  count = 0;
  res.ForEachHeader([&count](nostd::string_view name, nostd::string_view value) {
    if (name != "name1" && name != "name2" && name != "name3")
      return false;
    if (value != "value1_1" && value != "value1_2" && value != "value2" && value != "value3")
      return false;
    count++;
    return true;
  });
  ASSERT_EQ(count, 4);
}

TEST_F(BasicCurlHttpTests, SendGetRequest)
{
  received_requests_.clear();
  auto session_manager = std::make_shared<http_client::curl::HttpCurlClientFactory>()->Create();
  EXPECT_TRUE(session_manager != nullptr);

  auto session = session_manager->CreateSession("http://127.0.0.1:19000");
  auto request = session->CreateRequest();
  request->SetUri("get/");
  auto handler = std::make_shared<GetEventHandler>();
  session->SendRequest(handler);
  ASSERT_TRUE(waitForRequests(30, 1));
  session->FinishSession();
  ASSERT_TRUE(handler->is_called_.load(std::memory_order_acquire));
  ASSERT_TRUE(handler->got_response_.load(std::memory_order_acquire));
}

TEST_F(BasicCurlHttpTests, SendPostRequest)
{
  received_requests_.clear();
  auto session_manager = std::make_shared<http_client::curl::HttpCurlClientFactory>()->Create();
  EXPECT_TRUE(session_manager != nullptr);

  auto session = session_manager->CreateSession("http://127.0.0.1:19000");
  auto request = session->CreateRequest();
  request->SetUri("post/");
  request->SetMethod(http_client::Method::Post);

  const char *b          = "test-data";
  http_client::Body body = {b, b + std::strlen(b)};
  request->SetBody(body);
  request->AddHeader("Content-Type", "text/plain");
  auto handler = std::make_shared<PostEventHandler>();
  session->SendRequest(handler);
  ASSERT_TRUE(waitForRequests(30, 1));
  session->FinishSession();
  ASSERT_TRUE(handler->is_called_.load(std::memory_order_acquire));
  ASSERT_TRUE(handler->got_response_.load(std::memory_order_acquire));

  session_manager->CancelAllSessions();
  session_manager->FinishAllSessions();
}

// Send a body large enough to span several read callbacks and check it arrives whole, so a mistake
// in either CURLOPT_READFUNCTION or the seek callback registered beside it shows up as a corrupted
// or short upload.
TEST_F(BasicCurlHttpTests, SendPostRequestWithMultiChunkBody)
{
  received_requests_.clear();
  auto session_manager = std::make_shared<http_client::curl::HttpCurlClientFactory>()->Create();
  EXPECT_TRUE(session_manager != nullptr);

  auto session = session_manager->CreateSession("http://127.0.0.1:19000");
  auto request = session->CreateRequest();
  request->SetUri("post/");
  request->SetMethod(http_client::Method::Post);

  // Not a round number, so an off-by-one in the read cursor cannot land on a chunk boundary.
  constexpr size_t kBodySize = 257u * 1024u + 7u;
  http_client::Body body(kBodySize);
  for (size_t i = 0; i < kBodySize; ++i)
  {
    body[i] = static_cast<http_client::Byte>('a' + (i % 26));
  }
  const http_client::Body expected = body;

  request->SetBody(body);
  request->AddHeader("Content-Type", "application/octet-stream");
  auto handler = std::make_shared<PostEventHandler>();
  session->SendRequest(handler);
  ASSERT_TRUE(waitForRequests(30, 1));
  session->FinishSession();
  ASSERT_TRUE(handler->is_called_.load(std::memory_order_acquire));
  ASSERT_TRUE(handler->got_response_.load(std::memory_order_acquire));

  {
    std::unique_lock<std::mutex> lk(mtx_requests);
    ASSERT_EQ(received_requests_.size(), 1u);
    const auto &received = received_requests_[0].content;
    ASSERT_EQ(received.size(), expected.size());
    EXPECT_TRUE(std::equal(expected.begin(), expected.end(), received.begin()));
  }

  session_manager->CancelAllSessions();
  session_manager->FinishAllSessions();
}

// Cover both halves of the callback contract, the seeks it honours and the ones it refuses.
TEST_F(BasicCurlHttpTests, SeekCallbackRepositionsTheRequestBody)
{
  CustomEventHandler handler;
  http_client::HttpSslOptions no_ssl;
  http_client::Headers headers;
  const char *payload    = "0123456789";
  http_client::Body body = {payload, payload + std::strlen(payload)};

  curl::HttpOperation operation(http_client::Method::Post, "http://127.0.0.1:19000/post/", no_ssl,
                                &handler, headers, body, http_client::Compression::kNone, false,
                                curl::kDefaultHttpConnTimeout);

  using Peer = curl::HttpOperationTestPeer;

  Peer::SetReadCursor(operation, 10);
  EXPECT_EQ(CURL_SEEKFUNC_OK, Peer::Seek(operation, 4, SEEK_SET));
  EXPECT_EQ(4u, Peer::ReadCursor(operation));

  // Rewinding to the start is the case libcurl actually asks for.
  EXPECT_EQ(CURL_SEEKFUNC_OK, Peer::Seek(operation, 0, SEEK_SET));
  EXPECT_EQ(0u, Peer::ReadCursor(operation));

  // Seeking to exactly the end is in range and leaves nothing left to send.
  EXPECT_EQ(CURL_SEEKFUNC_OK, Peer::Seek(operation, 10, SEEK_SET));
  EXPECT_EQ(10u, Peer::ReadCursor(operation));

  // Everything below is refused, and must leave the cursor where it was.
  Peer::SetReadCursor(operation, 3);

  EXPECT_EQ(CURL_SEEKFUNC_CANTSEEK, Peer::Seek(operation, 11, SEEK_SET));
  EXPECT_EQ(CURL_SEEKFUNC_CANTSEEK, Peer::Seek(operation, -1, SEEK_SET));
  EXPECT_EQ(CURL_SEEKFUNC_CANTSEEK, Peer::Seek(operation, 0, SEEK_CUR));
  EXPECT_EQ(CURL_SEEKFUNC_CANTSEEK, Peer::Seek(operation, 0, SEEK_END));

  // An offset past the range of size_t must stay out of range. Narrowing it to size_t first
  // wrapped it back into the body on a build where size_t is 32 bits.
  EXPECT_EQ(CURL_SEEKFUNC_CANTSEEK,
            Peer::Seek(operation, static_cast<curl_off_t>(std::numeric_limits<uint32_t>::max()) + 4,
                       SEEK_SET));
  EXPECT_EQ(3u, Peer::ReadCursor(operation));

  EXPECT_EQ(CURL_SEEKFUNC_CANTSEEK, Peer::SeekNullUserData(0, SEEK_SET));
}

TEST_F(BasicCurlHttpTests, RequestTimeout)
{
  received_requests_.clear();
  auto session_manager = std::make_shared<http_client::curl::HttpCurlClientFactory>()->Create();
  EXPECT_TRUE(session_manager != nullptr);

  auto session = session_manager->CreateSession("192.0.2.0:19000");  // RFC 5737 TEST-NET-1
  auto request = session->CreateRequest();
  request->SetUri("get/");
  auto handler = std::make_shared<GetEventHandler>();
  session->SendRequest(handler);
  session->FinishSession();
  ASSERT_TRUE(handler->is_called_.load(std::memory_order_acquire));
  ASSERT_FALSE(handler->got_response_.load(std::memory_order_acquire));
}

TEST_F(BasicCurlHttpTests, CurlHttpOperations)
{
  http_client::HttpSslOptions no_ssl;

  GetEventHandler *handler = new GetEventHandler();

  const char *b          = "test-data";
  http_client::Body body = {b, b + std::strlen(b)};

  http_client::Headers headers = {
      {"name1", "value1_1"}, {"name1", "value1_2"}, {"name2", "value3"}, {"name3", "value3"}};

  http_client::Compression compression = http_client::Compression::kNone;

  curl::HttpOperation http_operations1(http_client::Method::Head, "/get", no_ssl, handler, headers,
                                       body, compression, true);
  http_operations1.Send();

  curl::HttpOperation http_operations2(http_client::Method::Get, "/get", no_ssl, handler, headers,
                                       body, compression, true);
  http_operations2.Send();

  curl::HttpOperation http_operations3(http_client::Method::Get, "/get", no_ssl, handler, headers,
                                       body, compression, false);
  http_operations3.Send();
  delete handler;
}

TEST_F(BasicCurlHttpTests, RetryPolicyEnabled)
{
  RetryEventHandler handler;
  http_client::HttpSslOptions no_ssl;
  http_client::Body body;
  http_client::Headers headers;
  http_client::Compression compression  = http_client::Compression::kNone;
  http_client::RetryPolicy retry_policy = {5, std::chrono::duration<float>{1.0f},
                                           std::chrono::duration<float>{5.0f}, 1.5f};

  curl::HttpOperation operation(http_client::Method::Post, "http://127.0.0.1:19000/retry/", no_ssl,
                                &handler, headers, body, compression, false,
                                curl::kDefaultHttpConnTimeout, false, false, retry_policy);

  ASSERT_EQ(CURLE_OK, operation.Send());
  ASSERT_TRUE(operation.IsRetryable());
}

TEST_F(BasicCurlHttpTests, RetryPolicyDisabled)
{
  RetryEventHandler handler;
  http_client::HttpSslOptions no_ssl;
  http_client::Body body;
  http_client::Headers headers;
  http_client::Compression compression     = http_client::Compression::kNone;
  http_client::RetryPolicy no_retry_policy = {0, std::chrono::duration<float>::zero(),
                                              std::chrono::duration<float>::zero(), 0.0f};

  curl::HttpOperation operation(http_client::Method::Post, "http://127.0.0.1:19000/retry/", no_ssl,
                                &handler, headers, body, compression, false,
                                curl::kDefaultHttpConnTimeout, false, false, no_retry_policy);

  ASSERT_EQ(CURLE_OK, operation.Send());
  ASSERT_FALSE(operation.IsRetryable());
}

TEST_F(BasicCurlHttpTests, ExponentialBackoffRetry)
{
  using ::testing::AllOf;
  using ::testing::Gt;
  using ::testing::Lt;

  RetryEventHandler handler;
  http_client::HttpSslOptions no_ssl;
  http_client::Body body;
  http_client::Headers headers;
  http_client::Compression compression  = http_client::Compression::kNone;
  http_client::RetryPolicy retry_policy = {4, std::chrono::duration<float>{1.0f},
                                           std::chrono::duration<float>{5.0f}, 2.0f};

  curl::HttpOperation operation(http_client::Method::Post, "http://127.0.0.1:19000/retry/", no_ssl,
                                &handler, headers, body, compression, false,
                                curl::kDefaultHttpConnTimeout, false, false, retry_policy);

  auto first_attempt_time = std::chrono::system_clock::now();
  ASSERT_EQ(CURLE_OK, operation.Send());
  ASSERT_TRUE(operation.IsRetryable());
  ASSERT_THAT(
      operation.NextRetryTime().time_since_epoch().count(),
      AllOf(Gt((first_attempt_time + std::chrono::milliseconds{750}).time_since_epoch().count()),
            Lt((first_attempt_time + std::chrono::milliseconds{1250}).time_since_epoch().count())));

  auto second_attempt_time = std::chrono::system_clock::now();
  ASSERT_EQ(CURLE_OK, operation.Send());
  ASSERT_TRUE(operation.IsRetryable());
  ASSERT_THAT(
      operation.NextRetryTime().time_since_epoch().count(),
      AllOf(
          Gt((second_attempt_time + std::chrono::milliseconds{1550}).time_since_epoch().count()),
          Lt((second_attempt_time + std::chrono::milliseconds{2450}).time_since_epoch().count())));

  auto third_attempt_time = std::chrono::system_clock::now();
  ASSERT_EQ(CURLE_OK, operation.Send());
  ASSERT_TRUE(operation.IsRetryable());
  ASSERT_THAT(
      operation.NextRetryTime().time_since_epoch().count(),
      AllOf(Gt((third_attempt_time + std::chrono::milliseconds{3150}).time_since_epoch().count()),
            Lt((third_attempt_time + std::chrono::milliseconds{4850}).time_since_epoch().count())));

  ASSERT_EQ(CURLE_OK, operation.Send());
  ASSERT_FALSE(operation.IsRetryable());
}

TEST_F(BasicCurlHttpTests, RetryDeadlineIsStableWithinAttempt)
{
  RetryEventHandler handler;
  http_client::HttpSslOptions no_ssl;
  http_client::Body body;
  http_client::Headers headers;
  http_client::Compression compression  = http_client::Compression::kNone;
  http_client::RetryPolicy retry_policy = {4, std::chrono::duration<float>{1.0f},
                                           std::chrono::duration<float>{5.0f}, 2.0f};

  curl::HttpOperation operation(http_client::Method::Post, "http://127.0.0.1:19000/retry/", no_ssl,
                                &handler, headers, body, compression, false,
                                curl::kDefaultHttpConnTimeout, false, false, retry_policy);

  ASSERT_EQ(CURLE_OK, operation.Send());
  ASSERT_TRUE(operation.IsRetryable());

  const auto retry_time = operation.NextRetryTime();
  for (int i = 0; i < 8; ++i)
  {
    EXPECT_EQ(retry_time, operation.NextRetryTime());
  }
}

TEST_F(BasicCurlHttpTests, RetryDeadlineIsReadyDuringResponseEvent)
{
  RetryDeadlineEventHandler handler;
  http_client::HttpSslOptions no_ssl;
  http_client::Body body;
  http_client::Headers headers;
  http_client::Compression compression  = http_client::Compression::kNone;
  http_client::RetryPolicy retry_policy = {4, std::chrono::duration<float>{1.0f},
                                           std::chrono::duration<float>{5.0f}, 2.0f};

  curl::HttpOperation operation(http_client::Method::Post, "http://127.0.0.1:19000/retry-after/",
                                no_ssl, &handler, headers, body, compression, false,
                                curl::kDefaultHttpConnTimeout, false, false, retry_policy);
  handler.operation_ = &operation;

  const auto before_send = std::chrono::system_clock::now();
  ASSERT_EQ(CURLE_OK, operation.Send());
  const auto after_send = std::chrono::system_clock::now();

  ASSERT_TRUE(operation.IsRetryable());
  ASSERT_EQ(1, handler.response_event_count_);
  EXPECT_EQ(handler.retry_time_during_response_, operation.NextRetryTime());
  EXPECT_GE(handler.retry_time_during_response_.time_since_epoch().count(),
            (before_send + std::chrono::seconds{2}).time_since_epoch().count());
  EXPECT_LE(handler.retry_time_during_response_.time_since_epoch().count(),
            (after_send + std::chrono::seconds{2}).time_since_epoch().count());
}

TEST_F(BasicCurlHttpTests, InvalidRetryAfterUsesStableBackoff)
{
  RetryDeadlineEventHandler handler;
  http_client::HttpSslOptions no_ssl;
  http_client::Body body;
  http_client::Headers headers;
  http_client::Compression compression  = http_client::Compression::kNone;
  http_client::RetryPolicy retry_policy = {4, std::chrono::duration<float>{1.0f},
                                           std::chrono::duration<float>{5.0f}, 2.0f};

  curl::HttpOperation operation(
      http_client::Method::Post, "http://127.0.0.1:19000/retry-after-invalid/", no_ssl, &handler,
      headers, body, compression, false, curl::kDefaultHttpConnTimeout, false, false, retry_policy);
  handler.operation_ = &operation;

  const auto before_send = std::chrono::system_clock::now();
  ASSERT_EQ(CURLE_OK, operation.Send());
  const auto after_send = std::chrono::system_clock::now();

  ASSERT_TRUE(operation.IsRetryable());
  ASSERT_EQ(1, handler.response_event_count_);
  for (int i = 0; i < 8; ++i)
  {
    EXPECT_EQ(handler.retry_time_during_response_, operation.NextRetryTime());
  }
  EXPECT_GE(handler.retry_time_during_response_.time_since_epoch().count(),
            (before_send + std::chrono::milliseconds{750}).time_since_epoch().count());
  EXPECT_LE(handler.retry_time_during_response_.time_since_epoch().count(),
            (after_send + std::chrono::milliseconds{1250}).time_since_epoch().count());
}

// A Retry-After beyond max_backoff closes the session. The IO loop used to queue it anyway, where
// it held back later retries and the background thread until the server's time.
TEST_F(BasicCurlHttpTests, RetryAfterBeyondMaxBackoffIsNotQueued)
{
  received_requests_.clear();
  curl::HttpClient http_client;
  const http_client::RetryPolicy retry_policy = {2, std::chrono::duration<float>{0.1f},
                                                 std::chrono::duration<float>{1.0f}, 1.0f};

  auto capped_session = http_client.CreateSession("http://127.0.0.1:19000");
  auto capped_request = capped_session->CreateRequest();
  capped_request->SetMethod(http_client::Method::Post);
  capped_request->SetUri("retry-after/");
  capped_request->SetRetryPolicy(retry_policy);
  auto capped_handler = std::make_shared<RetryEventHandler>();
  capped_session->SendRequest(capped_handler);
  capped_session->FinishSession();
  ASSERT_TRUE(capped_handler->got_response_.load(std::memory_order_acquire));

  auto session = http_client.CreateSession("http://127.0.0.1:19000");
  auto request = session->CreateRequest();
  request->SetMethod(http_client::Method::Post);
  request->SetUri("retry/");
  request->SetRetryPolicy(retry_policy);
  auto handler    = std::make_shared<RetryEventHandler>();
  auto started_at = std::chrono::steady_clock::now();
  session->SendRequest(handler);
  session->FinishSession();
  const auto retried_in = std::chrono::steady_clock::now() - started_at;
  ASSERT_TRUE(handler->got_response_.load(std::memory_order_acquire));

  started_at = std::chrono::steady_clock::now();
  http_client.WaitBackgroundThreadExit();
  const auto joined_in = std::chrono::steady_clock::now() - started_at;

  // The server asks for 30 s; the policy backs off for about 0.1 s.
  EXPECT_TRUE(retried_in < std::chrono::seconds{10})
      << "retry ms: " << std::chrono::duration_cast<std::chrono::milliseconds>(retried_in).count();
  EXPECT_TRUE(joined_in < std::chrono::seconds{10})
      << "join ms: " << std::chrono::duration_cast<std::chrono::milliseconds>(joined_in).count();

  std::unique_lock<std::mutex> lock_requests(mtx_requests);
  const auto hits = [this](const char *uri) {
    return std::count_if(
        received_requests_.begin(), received_requests_.end(),
        [uri](const HTTP_SERVER_NS::HttpRequest &received) { return received.uri == uri; });
  };
  EXPECT_EQ(1, hits("/retry-after/"));
  EXPECT_EQ(2, hits("/retry/"));
}

// The shutdown half of #4631: the closed session used to hold the join until the server's time.
TEST_F(BasicCurlHttpTests, RetryAfterBeyondMaxBackoffDoesNotDelayShutdown)
{
  received_requests_.clear();
  curl::HttpClient http_client;
  const http_client::RetryPolicy retry_policy = {2, std::chrono::duration<float>{0.1f},
                                                 std::chrono::duration<float>{1.0f}, 1.0f};

  auto session = http_client.CreateSession("http://127.0.0.1:19000");
  auto request = session->CreateRequest();
  request->SetMethod(http_client::Method::Post);
  request->SetUri("retry-after/");
  request->SetRetryPolicy(retry_policy);
  auto handler = std::make_shared<RetryEventHandler>();
  session->SendRequest(handler);
  session->FinishSession();
  ASSERT_TRUE(handler->got_response_.load(std::memory_order_acquire));

  const auto started_at = std::chrono::steady_clock::now();
  http_client.WaitBackgroundThreadExit();
  const auto joined_in = std::chrono::steady_clock::now() - started_at;

  // The server asks for 30 s.
  EXPECT_TRUE(joined_in < std::chrono::seconds{10})
      << "join ms: " << std::chrono::duration_cast<std::chrono::milliseconds>(joined_in).count();

  std::unique_lock<std::mutex> lock_requests(mtx_requests);
  EXPECT_EQ(1, std::count_if(received_requests_.begin(), received_requests_.end(),
                             [](const HTTP_SERVER_NS::HttpRequest &received) {
                               return received.uri == "/retry-after/";
                             }));
}

// CPU time of the whole process. std::clock() measures wall time on Windows.
std::chrono::microseconds ProcessCpuTime()
{
#ifdef _WIN32
  FILETIME created{}, exited{}, kernel{}, user{};
  GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
  // FILETIME counts 100 ns ticks.
  const auto ticks = [](const FILETIME &time) {
    return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
  };
  return std::chrono::microseconds{static_cast<std::int64_t>((ticks(kernel) + ticks(user)) / 10)};
#else
  return std::chrono::microseconds{
      static_cast<std::int64_t>(static_cast<double>(std::clock()) * 1000000 / CLOCKS_PER_SEC)};
#endif
}

// During shutdown the IO loop used to skip its poll while a retry waited out its backoff.
TEST_F(BasicCurlHttpTests, ShutdownDoesNotSpinWhileARetryIsQueued)
{
  received_requests_.clear();
  curl::HttpClient http_client;
  // Three waits: the first can still sleep on a poll the loop asked for before the join.
  const http_client::RetryPolicy retry_policy = {4, std::chrono::duration<float>{0.25f},
                                                 std::chrono::duration<float>{5.0f}, 2.0f};

  auto session = http_client.CreateSession("http://127.0.0.1:19000");
  auto request = session->CreateRequest();
  request->SetMethod(http_client::Method::Post);
  request->SetUri("retry/");
  request->SetRetryPolicy(retry_policy);
  auto handler = std::make_shared<RetryEventHandler>();
  session->SendRequest(handler);
  ASSERT_TRUE(waitForRequests(30, 1));

  const auto cpu_before = ProcessCpuTime();
  const auto started_at = std::chrono::steady_clock::now();
  http_client.WaitBackgroundThreadExit();
  const auto joined_in = std::chrono::steady_clock::now() - started_at;
  const auto cpu_used  = ProcessCpuTime() - cpu_before;

  session->FinishSession();
  ASSERT_TRUE(handler->got_response_.load(std::memory_order_acquire));

  std::unique_lock<std::mutex> lock_requests(mtx_requests);
  EXPECT_EQ(4, std::count_if(received_requests_.begin(), received_requests_.end(),
                             [](const HTTP_SERVER_NS::HttpRequest &received) {
                               return received.uri == "/retry/";
                             }));

#ifdef __APPLE__
  GTEST_SKIP() << "The test server's kqueue reactor spins while a connection is open";
#endif
  EXPECT_TRUE(cpu_used * 2 < joined_in)
      << "join ms: " << std::chrono::duration_cast<std::chrono::milliseconds>(joined_in).count()
      << ", CPU ms: " << std::chrono::duration_cast<std::chrono::milliseconds>(cpu_used).count();
}

// A cancel that arrives once the server has answered used to deliver Cancelled and the response,
// so a handler treating either as terminal saw one request finish twice.
TEST_F(BasicCurlHttpTests, ACancelAfterTheResponseReportsOneOutcome)
{
  received_requests_.clear();
  auto session_manager = std::make_shared<http_client::curl::HttpCurlClientFactory>()->Create();
  EXPECT_TRUE(session_manager != nullptr);

  auto session = session_manager->CreateSession("http://127.0.0.1:19000");
  auto request = session->CreateRequest();
  request->SetUri("get/");

  auto handler            = std::make_shared<TerminalCountingHandler>();
  handler->cancel_target_ = session.get();
  handler->cancel_at_     = http_client::SessionState::Response;

  session->SendRequest(handler);
  ASSERT_TRUE(waitForRequests(30, 1));
  session->FinishSession();

  EXPECT_TRUE(handler->got_response_.load(std::memory_order_acquire));
  EXPECT_EQ(1, handler->terminal_count_.load(std::memory_order_acquire));

  session_manager->FinishAllSessions();
}

// The other arm of the same callback, which nothing exercised. Nothing listens on 19937, so the
// connection fails and PerformCurlMessage dispatches ConnectFailed from the IO thread. Cancelling
// there leaves the state short of Response with the abort flag raised, which is what the arm
// needs, and keeps Abort() on the thread that owns the easy handle.
TEST_F(BasicCurlHttpTests, ACancelBeforeTheResponseReportsCancelled)
{
  received_requests_.clear();
  auto session_manager = std::make_shared<http_client::curl::HttpCurlClientFactory>()->Create();
  EXPECT_TRUE(session_manager != nullptr);

  auto session = session_manager->CreateSession("http://127.0.0.1:19937");
  auto request = session->CreateRequest();
  request->SetUri("get/");

  auto handler            = std::make_shared<TerminalCountingHandler>();
  handler->cancel_target_ = session.get();
  handler->cancel_at_     = http_client::SessionState::ConnectFailed;

  session->SendRequest(handler);
  session->FinishSession();

  EXPECT_FALSE(handler->got_response_.load(std::memory_order_acquire));
  // Counted by its empty reason so the assertion holds the arm this covers rather than whatever
  // else reports a cancel.
  EXPECT_EQ(1, handler->cancelled_from_callback_.load(std::memory_order_acquire));
  EXPECT_NE(handler->cancelled_from_, std::this_thread::get_id())
      << "this case cancels from an event the IO thread dispatches";

  session_manager->FinishAllSessions();
}

// NextRetryTime draws the backoff jitter from an engine that used to be a shared static, so
// two clients retrying at the same time wrote the same std::mt19937. The case passes either
// way, since a data race is not a functional failure. It is here for the sanitizer builds.
TEST_F(BasicCurlHttpTests, RetryJitterIsNotSharedAcrossThreads)
{
  opentelemetry::ext::http::client::HttpSslOptions ssl_options;
  opentelemetry::ext::http::client::Headers request_headers;
  opentelemetry::ext::http::client::Body request_body;

  http_client::curl::HttpOperation first(http_client::Method::Get, "http://127.0.0.1:19000/",
                                         ssl_options, nullptr, request_headers, request_body);
  http_client::curl::HttpOperation second(http_client::Method::Get, "http://127.0.0.1:19000/",
                                          ssl_options, nullptr, request_headers, request_body);

  std::thread drawing_first([&first] {
    for (int i = 0; i < 200; ++i)
    {
      (void)first.NextRetryTime();
    }
  });
  std::thread drawing_second([&second] {
    for (int i = 0; i < 200; ++i)
    {
      (void)second.NextRetryTime();
    }
  });

  drawing_first.join();
  drawing_second.join();
}

// resetMultiHandle used to hold sessions_m_ across CancelSession and doRemoveSessions, which
// take it again on the same thread. One registered session is enough to reach both.
TEST_F(BasicCurlHttpTests, ResetMultiHandleWithASessionDoesNotDeadlock)
{
  auto client = std::make_shared<http_client::curl::HttpClient>();

  auto session = client->CreateSession("http://127.0.0.1:19000");
  ASSERT_TRUE(session != nullptr);

  http_client::curl::HttpClientTestPeer::ResetMultiHandle(*client);

  client->FinishAllSessions();
}

// The reproduction from #4396. A handler that sends again from OnResponse replaces the operation
// whose Cleanup is running that handler, and Cleanup reads that operation again on the way out.
TEST_F(BasicCurlHttpTests, ASecondRequestFromInsideTheResponseIsRefused)
{
  received_requests_.clear();
  auto session_manager = std::make_shared<http_client::curl::HttpCurlClientFactory>()->Create();
  ASSERT_TRUE(session_manager != nullptr);

  auto session = session_manager->CreateSession("http://127.0.0.1:19000");
  auto request = session->CreateRequest();
  request->SetUri("get/");

  auto handler      = std::make_shared<ReentrantSendHandler>();
  handler->session_ = session.get();
  handler->self_    = handler;

  session->SendRequest(handler);
  ASSERT_TRUE(waitForRequests(30, 1));
  session->FinishSession();

  EXPECT_TRUE(handler->got_response_.load(std::memory_order_acquire));
  EXPECT_EQ(1, handler->create_failed_.load(std::memory_order_acquire));

  session_manager->FinishAllSessions();
}

// The same thing without the re-entrancy, and the request the first send is reading from is not
// replaced under it either.
TEST_F(BasicCurlHttpTests, ASessionSendsOneRequest)
{
  received_requests_.clear();
  auto session_manager = std::make_shared<http_client::curl::HttpCurlClientFactory>()->Create();
  ASSERT_TRUE(session_manager != nullptr);

  auto session = session_manager->CreateSession("http://127.0.0.1:19000");
  auto request = session->CreateRequest();
  request->SetUri("get/");

  auto first = std::make_shared<ReentrantSendHandler>();
  session->SendRequest(first);
  ASSERT_TRUE(waitForRequests(30, 1));
  session->FinishSession();

  EXPECT_TRUE(first->got_response_.load(std::memory_order_acquire));
  EXPECT_EQ(0, first->create_failed_.load(std::memory_order_acquire));

  auto again = session->CreateRequest();
  EXPECT_EQ(request.get(), again.get());

  auto second = std::make_shared<ReentrantSendHandler>();
  session->SendRequest(second);
  EXPECT_EQ(1, second->create_failed_.load(std::memory_order_acquire));
  EXPECT_FALSE(second->got_response_.load(std::memory_order_acquire));

  session_manager->FinishAllSessions();
}

// The caller-thread side of the same cancel. The server handler takes mtx_requests before it
// answers, so holding it keeps a response from racing the cancel and the abort lands while the
// IO thread is still driving the easy handle. That pairing is what #4369 caught.
TEST_F(BasicCurlHttpTests, ACancelFromTheCallerThreadReportsCancelled)
{
  received_requests_.clear();
  auto session_manager = std::make_shared<http_client::curl::HttpCurlClientFactory>()->Create();
  EXPECT_TRUE(session_manager != nullptr);

  auto session = session_manager->CreateSession("http://127.0.0.1:19000");
  auto request = session->CreateRequest();
  request->SetUri("get/");

  auto handler = std::make_shared<TerminalCountingHandler>();

  {
    std::unique_lock<std::mutex> lock_requests(mtx_requests);
    session->SendRequest(handler);
    session->CancelSession();
    session->FinishSession();
  }

  EXPECT_FALSE(handler->got_response_.load(std::memory_order_acquire));
  EXPECT_EQ(1, handler->cancelled_from_callback_.load(std::memory_order_acquire));

  session_manager->FinishAllSessions();
}

// The same cancel again, repeated, because #4369 is a race and one attempt proves little.
// Nothing listens on 19937, so every attempt fails to connect and the IO thread reaches Cleanup
// while the caller is still inside CancelSession, which is the overlap the race needs. Under a
// thread sanitizer this reports against the unfixed client on every run.
TEST_F(BasicCurlHttpTests, RepeatedCallerThreadCancelsAreClean)
{
  int terminal_total = 0;

  for (int i = 0; i < 20; ++i)
  {
    auto session_manager = std::make_shared<http_client::curl::HttpCurlClientFactory>()->Create();
    ASSERT_TRUE(session_manager != nullptr);

    auto session = session_manager->CreateSession("http://127.0.0.1:19937");
    auto request = session->CreateRequest();
    request->SetUri("get/");

    auto handler = std::make_shared<TerminalCountingHandler>();
    session->SendRequest(handler);
    session->CancelSession();
    session->FinishSession();
    session_manager->FinishAllSessions();

    EXPECT_FALSE(handler->got_response_.load(std::memory_order_acquire));
    terminal_total += handler->terminal_count_.load(std::memory_order_acquire);
  }

  // A lower bound, not a count: #4360 tracks the same cancel arriving twice, and how many
  // arrive is not what this case decides.
  EXPECT_GE(terminal_total, 20);
}

TEST_F(BasicCurlHttpTests, SendGetRequestSync)
{
  received_requests_.clear();
  curl::HttpClientSync http_client;

  http_client::Headers m1 = {};
  auto result             = http_client.GetNoSsl("http://127.0.0.1:19000/get/", m1);
  EXPECT_EQ(result, true);
  EXPECT_EQ(result.GetSessionState(), http_client::SessionState::Response);
}

TEST_F(BasicCurlHttpTests, HandlerRequestedCloseKeepsServerUsable)
{
  curl::HttpClientSync http_client;
  http_client::Headers m1 = {};

  // A handler returning -1 closes the connection without a response. The server used to keep
  // reading and writing the Connection it had just erased, which AddressSanitizer reports as
  // a use-after-free on this request.
  auto closed = http_client.GetNoSsl("http://127.0.0.1:19000/close/", m1);
  ASSERT_EQ(closed, false);

  // Prove the request actually reached the handler. Without this, an unregistered route or a
  // typo would leave the server answering 404 and the assertion above would be measuring the
  // wrong thing.
  EXPECT_EQ(close_requests_.load(std::memory_order_relaxed), 1U);

  // The server has to still be serving afterwards.
  auto result = http_client.GetNoSsl("http://127.0.0.1:19000/get/", m1);
  EXPECT_EQ(result, true);
  EXPECT_EQ(result.GetSessionState(), http_client::SessionState::Response);
}

TEST_F(BasicCurlHttpTests, SendGetRequestSyncTimeout)
{
  received_requests_.clear();
  curl::HttpClientSync http_client;

  http_client::Headers m1 = {};
  auto result             = http_client.GetNoSsl("https://192.0.2.0:19000/get/", m1);
  EXPECT_EQ(result, false);

  // When network is under proxy, it may connect success but closed by peer when send data
  EXPECT_TRUE(result.GetSessionState() == http_client::SessionState::ConnectFailed ||
              result.GetSessionState() == http_client::SessionState::SendFailed);
}

TEST_F(BasicCurlHttpTests, SendPostRequestSync)
{
  received_requests_.clear();
  curl::HttpClientSync http_client;

  http_client::Headers m1 = {};
  http_client::Body body  = {};
  auto result             = http_client.PostNoSsl("http://127.0.0.1:19000/post/", body, m1);
  EXPECT_EQ(result, true);
  EXPECT_EQ(result.GetSessionState(), http_client::SessionState::Response);
}

TEST_F(BasicCurlHttpTests, GetBaseUri)
{
  curl::HttpClient session_manager;

  auto session = session_manager.CreateSession("127.0.0.1:80");
  ASSERT_EQ(std::static_pointer_cast<curl::Session>(session)->GetBaseUri(), "http://127.0.0.1:80/");

  session = session_manager.CreateSession("https://127.0.0.1:443");
  ASSERT_EQ(std::static_pointer_cast<curl::Session>(session)->GetBaseUri(),
            "https://127.0.0.1:443/");

  session = session_manager.CreateSession("http://127.0.0.1:31339");
  ASSERT_EQ(std::static_pointer_cast<curl::Session>(session)->GetBaseUri(),
            "http://127.0.0.1:31339/");
}

// DISABLED, see https://github.com/open-telemetry/opentelemetry-cpp/issues/3535
TEST_F(DISABLED_BasicCurlHttpTests, SendGetRequestAsync)
{
  curl::HttpClient http_client;

  for (int round = 0; round < 2; ++round)
  {
    received_requests_.clear();
    static constexpr const unsigned batch_count = 5;
    std::shared_ptr<http_client::Session> sessions[batch_count];
    std::shared_ptr<GetEventHandler> handlers[batch_count];
    for (unsigned i = 0; i < batch_count; ++i)
    {
      sessions[i]  = http_client.CreateSession("http://127.0.0.1:19000/get/");
      auto request = sessions[i]->CreateRequest();
      request->SetMethod(http_client::Method::Get);
      request->SetUri("get/");

      handlers[i] = std::make_shared<GetEventHandler>();

      // Lock mtx_requests to prevent response, we will check IsSessionActive() in the end
      std::unique_lock<std::mutex> lock_requests(mtx_requests);
      sessions[i]->SendRequest(handlers[i]);
      ASSERT_TRUE(sessions[i]->IsSessionActive());
    }

    ASSERT_TRUE(waitForRequests(30, batch_count));

    for (unsigned i = 0; i < batch_count; ++i)
    {
      sessions[i]->FinishSession();
      ASSERT_FALSE(sessions[i]->IsSessionActive());

      ASSERT_TRUE(handlers[i]->is_called_.load(std::memory_order_acquire));

      // TODO: Spurious test failures here.
      ASSERT_TRUE(handlers[i]->got_response_.load(std::memory_order_acquire));
    }

    http_client.WaitBackgroundThreadExit();
  }
}

TEST_F(BasicCurlHttpTests, SendGetRequestAsyncTimeout)
{
  received_requests_.clear();
  curl::HttpClient http_client;

  static constexpr const unsigned batch_count = 5;
  std::shared_ptr<http_client::Session> sessions[batch_count];
  std::shared_ptr<GetEventHandler> handlers[batch_count];
  for (unsigned i = 0; i < batch_count; ++i)
  {
    sessions[i]  = http_client.CreateSession("https://192.0.2.0:19000/get/");
    auto request = sessions[i]->CreateRequest();
    request->SetMethod(http_client::Method::Get);
    request->SetUri("get/");
    request->SetTimeoutMs(std::chrono::milliseconds(256));

    handlers[i] = std::make_shared<GetEventHandler>();

    // Lock mtx_requests to prevent response, we will check IsSessionActive() in the end
    std::unique_lock<std::mutex> lock_requests(mtx_requests);
    sessions[i]->SendRequest(handlers[i]);
    ASSERT_TRUE(sessions[i]->IsSessionActive() ||
                handlers[i]->is_called_.load(std::memory_order_acquire));
  }

  for (unsigned i = 0; i < batch_count; ++i)
  {
    sessions[i]->FinishSession();
    ASSERT_FALSE(sessions[i]->IsSessionActive());

    ASSERT_TRUE(handlers[i]->is_called_.load(std::memory_order_acquire));
    ASSERT_FALSE(handlers[i]->got_response_.load(std::memory_order_acquire));
  }
}

TEST_F(BasicCurlHttpTests, SendPostRequestAsync)
{
  curl::HttpClient http_client;

  for (int round = 0; round < 2; ++round)
  {
    received_requests_.clear();
    auto handler = std::make_shared<PostEventHandler>();

    static constexpr const unsigned batch_count = 5;
    std::shared_ptr<http_client::Session> sessions[batch_count];
    for (auto &session : sessions)
    {
      session      = http_client.CreateSession("http://127.0.0.1:19000/post/");
      auto request = session->CreateRequest();
      request->SetMethod(http_client::Method::Post);
      request->SetUri("post/");

      // Lock mtx_requests to prevent response, we will check IsSessionActive() in the end
      std::unique_lock<std::mutex> lock_requests(mtx_requests);
      session->SendRequest(handler);
      ASSERT_TRUE(session->IsSessionActive());
    }

    ASSERT_TRUE(waitForRequests(30, batch_count));

    for (auto &session : sessions)
    {
      session->FinishSession();
      ASSERT_FALSE(session->IsSessionActive());
    }

    ASSERT_TRUE(handler->is_called_.load(std::memory_order_acquire));
    ASSERT_TRUE(handler->got_response_.load(std::memory_order_acquire));

    http_client.WaitBackgroundThreadExit();
  }
}

TEST_F(BasicCurlHttpTests, FinishInAsyncCallback)
{
  curl::HttpClient http_client;

  for (int round = 0; round < 2; ++round)
  {
    received_requests_.clear();
    static constexpr const unsigned batch_count = 5;
    std::shared_ptr<http_client::Session> sessions[batch_count];
    std::shared_ptr<FinishInCallbackHandler> handlers[batch_count];
    for (unsigned i = 0; i < batch_count; ++i)
    {
      sessions[i]  = http_client.CreateSession("http://127.0.0.1:19000/get/");
      auto request = sessions[i]->CreateRequest();
      request->SetMethod(http_client::Method::Get);
      request->SetUri("get/");

      handlers[i] = std::make_shared<FinishInCallbackHandler>(sessions[i]);

      // Lock mtx_requests to prevent response, we will check IsSessionActive() in the end
      std::unique_lock<std::mutex> lock_requests(mtx_requests);
      sessions[i]->SendRequest(handlers[i]);
      ASSERT_TRUE(sessions[i]->IsSessionActive());
    }

    http_client.WaitBackgroundThreadExit();
    ASSERT_TRUE(waitForRequests(300, batch_count));

    for (unsigned i = 0; i < batch_count; ++i)
    {
      ASSERT_FALSE(sessions[i]->IsSessionActive());

      ASSERT_TRUE(handlers[i]->is_called_.load(std::memory_order_acquire));
      ASSERT_TRUE(handlers[i]->got_response_.load(std::memory_order_acquire));
    }
  }
}

// Destroying the client wakes the polling background thread instead of letting it sleep out
// scheduled_delay_milliseconds_. A missed wakeup is slow rather than wrong, so the bound is the
// assertion: measured, the quit is under a millisecond and a slept out poll is 256 ms.
TEST_F(BasicCurlHttpTests, ElegantQuitQuick)
{
  received_requests_.clear();
  auto http_client = std::make_shared<http_client::curl::HttpCurlClientFactory>()->Create();
  std::static_pointer_cast<curl::HttpClient>(http_client)->MaybeSpawnBackgroundThread();
  // start background first, then test it could wakeup
  auto session = http_client->CreateSession("http://127.0.0.1:19000/get/");
  auto request = session->CreateRequest();
  request->SetUri("get/");
  auto handler = std::make_shared<GetEventHandler>();
  session->SendRequest(handler);

  // Sending is not what is timed, so a slow request must not read as a slow quit.
  ASSERT_TRUE(waitForRequests(30, 1));
  session->FinishSession();
  ASSERT_TRUE(handler->is_called_.load(std::memory_order_acquire));
  ASSERT_TRUE(handler->got_response_.load(std::memory_order_acquire));

  auto beg = std::chrono::system_clock::now();
  http_client->FinishAllSessions();
  http_client.reset();
  auto cost = std::chrono::system_clock::now() - beg;

  // background_thread_wait_for_ keeps the thread alive here and must not delay the quit.
  ASSERT_TRUE(cost < std::chrono::milliseconds{100})
      << "cost ms: " << std::chrono::duration_cast<std::chrono::milliseconds>(cost).count()
      << " libcurl version: 0x" << std::hex << LIBCURL_VERSION_NUM;
}

TEST_F(BasicCurlHttpTests, BackgroundThreadWaitMore)
{
  {
    curl::HttpClient http_client;
    http_client.MaybeSpawnBackgroundThread();
    std::this_thread::sleep_for(std::chrono::milliseconds{10});
#if LIBCURL_VERSION_NUM >= 0x074200
    ASSERT_FALSE(http_client.MaybeSpawnBackgroundThread());
#else
    // low version curl do not support delay quit, so old background would quit
    ASSERT_TRUE(http_client.MaybeSpawnBackgroundThread());
#endif
  }
  {
    curl::HttpClient http_client;
    http_client.SetBackgroundWaitFor(std::chrono::milliseconds::zero());
    http_client.MaybeSpawnBackgroundThread();
    std::this_thread::sleep_for(std::chrono::milliseconds{10});
    // we can disable delay quit by set wait for 0
    ASSERT_TRUE(http_client.MaybeSpawnBackgroundThread());
  }
}

#ifdef ENABLE_OTLP_COMPRESSION_PREVIEW
struct GzipEventHandler : public CustomEventHandler
{
  void OnResponse(http_client::Response & /* response */) noexcept override {}

  void OnEvent(http_client::SessionState state, nostd::string_view reason) noexcept override
  {
    is_called_ = true;
    state_     = state;
    reason_    = std::string{reason};
  }

  bool is_called_                  = false;
  http_client::SessionState state_ = static_cast<http_client::SessionState>(-1);
  std::string reason_;
};

// A request whose compression step fails reports CreateFailed and is not sent.
//
// The failure is arranged, not injected: deflateInPlace() gets the body's own size as its output
// budget, and one byte cannot hold a gzip header, so it returns Z_BUF_ERROR.
TEST_F(BasicCurlHttpTests, AFailedCompressionStopsTheRequest)
{
  received_requests_.clear();
  auto session_manager = std::make_shared<http_client::curl::HttpCurlClientFactory>()->Create();
  ASSERT_TRUE(session_manager != nullptr);

  auto session = session_manager->CreateSession("http://127.0.0.1:19000");
  auto request = session->CreateRequest();
  request->SetUri("post/");
  request->SetMethod(http_client::Method::Post);

  http_client::Body body(1);
  request->SetBody(body);
  request->AddHeader("Content-Type", "text/plain");
  request->SetCompression(opentelemetry::ext::http::client::Compression::kGzip);

  auto handler = std::make_shared<GzipEventHandler>();
  session->SendRequest(handler);

  // Asserted rather than assumed: a change that made this body compressible would otherwise leave
  // the case passing while testing nothing.
  ASSERT_TRUE(handler->is_called_) << "the compression did not fail, so nothing was tested";
  ASSERT_EQ(handler->state_, http_client::SessionState::CreateFailed);

  session->FinishSession();
  session_manager->FinishAllSessions();

  // Long enough that a request which was going to be sent has been. The server records every
  // request it receives, including one whose body is unreadable.
  std::this_thread::sleep_for(std::chrono::milliseconds{500});

  std::unique_lock<std::mutex> lk1(mtx_requests);
  EXPECT_TRUE(received_requests_.empty())
      << "a request the caller was told had failed was sent anyway";
}

TEST_F(BasicCurlHttpTests, GzipCompressibleData)
{
  received_requests_.clear();
  auto session_manager = std::make_shared<http_client::curl::HttpCurlClientFactory>()->Create();
  EXPECT_TRUE(session_manager != nullptr);

  auto session = session_manager->CreateSession("http://127.0.0.1:19000");
  auto request = session->CreateRequest();
  request->SetUri("post/");
  request->SetMethod(http_client::Method::Post);

  const auto original_size = 500UL;
  http_client::Body body(original_size);
  std::iota(body.begin(), body.end(), 0);
  request->SetBody(body);
  request->AddHeader("Content-Type", "text/plain");
  request->SetCompression(opentelemetry::ext::http::client::Compression::kGzip);
  auto handler = std::make_shared<GzipEventHandler>();
  session->SendRequest(handler);
  ASSERT_TRUE(waitForRequests(30, 1));
  session->FinishSession();
  ASSERT_TRUE(handler->is_called_);
  ASSERT_EQ(handler->state_, http_client::SessionState::Response);
  ASSERT_TRUE(handler->reason_.empty());

  auto http_request =
      dynamic_cast<opentelemetry::ext::http::client::curl::Request *>(request.get());
  ASSERT_TRUE(http_request != nullptr);
  ASSERT_LT(http_request->body_.size(), original_size);

  session_manager->CancelAllSessions();
  session_manager->FinishAllSessions();
}

TEST_F(BasicCurlHttpTests, GzipIncompressibleData)
{
  received_requests_.clear();
  auto session_manager = std::make_shared<http_client::curl::HttpCurlClientFactory>()->Create();
  EXPECT_TRUE(session_manager != nullptr);

  auto session = session_manager->CreateSession("http://127.0.0.1:19000");
  auto request = session->CreateRequest();
  request->SetUri("post/");
  request->SetMethod(http_client::Method::Post);

  // Random data generated using code snippet below.
  //   const auto original_size = 500UL;
  //   http_client::Body body(original_size);
  //   std::random_device rd;
  //   std::mt19937 gen(rd());
  //   std::uniform_int_distribution<> uid(1, 255);
  //   std::generate(body.begin(), body.end(), [&]() { return uid(gen); });

  // The input values are fixed to make the test repeatable in the event that some distributions
  // might yield results that are, in fact, compressible.
  http_client::Body body = {
      140, 198, 12,  56,  165, 185, 173, 20,  13,  83,  127, 223, 77,  38,  224, 43,  236, 10,  178,
      75,  169, 157, 136, 199, 74,  30,  148, 195, 51,  30,  225, 21,  121, 219, 7,   155, 198, 121,
      205, 102, 80,  38,  132, 202, 45,  229, 206, 90,  150, 202, 53,  221, 54,  37,  172, 90,  238,
      248, 191, 240, 109, 227, 248, 41,  251, 121, 35,  226, 107, 122, 15,  242, 203, 45,  64,  195,
      186, 23,  1,   158, 61,  196, 182, 26,  201, 47,  211, 241, 251, 209, 255, 170, 181, 192, 89,
      133, 176, 60,  178, 97,  168, 223, 152, 9,   118, 98,  169, 240, 170, 15,  13,  161, 24,  57,
      123, 117, 230, 30,  244, 117, 238, 255, 198, 232, 95,  148, 37,  61,  67,  103, 31,  240, 52,
      21,  145, 175, 201, 86,  19,  61,  228, 76,  131, 185, 111, 149, 203, 143, 16,  142, 95,  173,
      42,  106, 39,  203, 116, 235, 20,  162, 112, 173, 112, 70,  126, 191, 210, 219, 90,  145, 126,
      118, 43,  241, 101, 66,  175, 179, 5,   233, 208, 164, 180, 83,  214, 194, 173, 29,  179, 149,
      75,  202, 17,  152, 139, 130, 94,  247, 142, 249, 159, 224, 205, 131, 93,  82,  186, 226, 210,
      84,  17,  212, 155, 61,  226, 103, 152, 37,  3,   193, 216, 219, 203, 101, 99,  33,  59,  38,
      106, 62,  232, 127, 44,  125, 90,  169, 148, 238, 34,  106, 12,  221, 90,  173, 67,  122, 232,
      161, 89,  198, 43,  241, 195, 248, 219, 35,  47,  200, 11,  227, 168, 246, 243, 103, 38,  17,
      203, 237, 203, 158, 204, 89,  231, 19,  24,  25,  199, 160, 233, 43,  117, 144, 196, 117, 152,
      42,  121, 189, 217, 202, 221, 250, 157, 237, 47,  29,  64,  32,  10,  32,  243, 28,  114, 158,
      228, 102, 36,  191, 139, 217, 161, 162, 186, 19,  141, 212, 49,  1,   239, 153, 107, 249, 31,
      235, 138, 73,  80,  58,  152, 15,  149, 50,  42,  84,  75,  95,  82,  56,  86,  143, 45,  214,
      11,  184, 164, 181, 249, 74,  184, 26,  207, 165, 162, 240, 154, 90,  56,  175, 72,  4,   166,
      188, 78,  232, 87,  243, 50,  59,  62,  175, 213, 210, 182, 31,  123, 91,  118, 98,  249, 23,
      170, 240, 228, 236, 121, 87,  132, 129, 250, 41,  227, 204, 250, 147, 145, 109, 149, 210, 21,
      174, 165, 127, 234, 64,  211, 52,  93,  126, 117, 231, 216, 210, 15,  16,  2,   167, 215, 178,
      104, 245, 119, 211, 235, 120, 135, 202, 117, 150, 101, 94,  201, 136, 179, 205, 167, 212, 236,
      7,   178, 132, 228, 65,  230, 90,  171, 109, 31,  83,  31,  210, 123, 136, 76,  186, 81,  205,
      63,  35,  21,  121, 152, 22,  242, 199, 106, 217, 199, 211, 206, 165, 88,  77,  112, 108, 193,
      122, 8,   193, 74,  91,  50,  6,   156, 185, 165, 15,  92,  116, 3,   18,  244, 165, 191, 2,
      183, 9,   164, 116, 75,  127};

  request->SetBody(body);
  request->AddHeader("Content-Type", "text/plain");
  request->SetCompression(opentelemetry::ext::http::client::Compression::kGzip);
  auto handler = std::make_shared<GzipEventHandler>();
  session->SendRequest(handler);

  // deflateInPlace() overwrites part of the caller's buffer before reporting that the result will
  // not fit, so no payload survives to send uncompressed. Whether to keep one is #4360.
  ASSERT_TRUE(handler->is_called_);
  ASSERT_EQ(handler->state_, http_client::SessionState::CreateFailed);

  session->FinishSession();
  session_manager->CancelAllSessions();
  session_manager->FinishAllSessions();

  std::this_thread::sleep_for(std::chrono::milliseconds{500});
  std::unique_lock<std::mutex> lk1(mtx_requests);
  EXPECT_TRUE(received_requests_.empty())
      << "a body the compression step had already overwritten was sent anyway";
}
#endif  // ENABLE_OTLP_COMPRESSION_PREVIEW

#ifdef ENABLE_THREAD_INSTRUMENTATION_PREVIEW
class CountingGatedThreadInstrumentation : public opentelemetry::sdk::common::ThreadInstrumentation
{
public:
  void OnStart() override
  {
    started_count_.fetch_add(1, std::memory_order_acq_rel);
    const int current = active_count_.fetch_add(1, std::memory_order_acq_rel) + 1;
    int prev          = max_concurrent_count_.load(std::memory_order_acquire);
    while (current > prev &&
           !max_concurrent_count_.compare_exchange_weak(prev, current, std::memory_order_acq_rel))
    {
    }
    if (gate_on_start_.load(std::memory_order_acquire))
    {
      std::unique_lock<std::mutex> lock(m_);
      if (!on_start_entered_)
      {
        on_start_entered_ = true;
        cv_.notify_all();
        cv_.wait(lock, [this]() { return on_start_released_; });
      }
    }
  }

  void OnEnd() override
  {
    if (gate_on_end_.load(std::memory_order_acquire))
    {
      std::unique_lock<std::mutex> lock(m_);
      if (!on_end_entered_)
      {
        on_end_entered_ = true;
        cv_.notify_all();
        cv_.wait(lock, [this]() { return on_end_released_; });
      }
    }
    ended_count_.fetch_add(1, std::memory_order_acq_rel);
    active_count_.fetch_sub(1, std::memory_order_acq_rel);
  }

  bool WaitForOnStart(std::chrono::milliseconds timeout)
  {
    std::unique_lock<std::mutex> lock(m_);
    return cv_.wait_for(lock, timeout, [this]() { return on_start_entered_; });
  }

  void ReleaseOnStart()
  {
    std::lock_guard<std::mutex> lock(m_);
    on_start_released_ = true;
    cv_.notify_all();
  }

  bool WaitForOnEnd(std::chrono::milliseconds timeout)
  {
    std::unique_lock<std::mutex> lock(m_);
    return cv_.wait_for(lock, timeout, [this]() { return on_end_entered_; });
  }

  void ReleaseOnEnd()
  {
    std::lock_guard<std::mutex> lock(m_);
    on_end_released_ = true;
    cv_.notify_all();
  }

  std::atomic<int> started_count_{0};
  std::atomic<int> ended_count_{0};
  std::atomic<int> active_count_{0};
  std::atomic<int> max_concurrent_count_{0};
  std::atomic<bool> gate_on_start_{false};
  std::atomic<bool> gate_on_end_{false};

private:
  std::mutex m_;
  std::condition_variable cv_;
  bool on_start_entered_{false};
  bool on_start_released_{false};
  bool on_end_entered_{false};
  bool on_end_released_{false};
};

static bool WaitUntil(const std::function<bool()> &predicate, std::chrono::milliseconds timeout)
{
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (std::chrono::steady_clock::now() < deadline)
  {
    if (predicate())
    {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return predicate();
}

// Regression test for #4665: a concurrent SendRequest during WaitBackgroundThreadExit must not
// spawn a second background IO thread or race with HttpClient teardown.
TEST_F(BasicCurlHttpTests, WaitBackgroundThreadExitPreventsSecondThreadOnConcurrentSend)
{
  received_requests_.clear();
  auto instrumentation = std::make_shared<CountingGatedThreadInstrumentation>();
  instrumentation->gate_on_start_.store(true, std::memory_order_release);

  {
    curl::HttpClient http_client(instrumentation);
    ASSERT_TRUE(http_client.MaybeSpawnBackgroundThread());
    ASSERT_TRUE(instrumentation->WaitForOnStart(std::chrono::seconds(5)));

    std::thread waiter([&http_client]() { http_client.WaitBackgroundThreadExit(); });
    ASSERT_TRUE(WaitUntil(
        [&http_client]() {
          return !http_client::curl::HttpClientTestPeer::HasBackgroundThread(http_client);
        },
        std::chrono::seconds(5)));

    auto session = http_client.CreateSession("https://192.0.2.0:19000/get/");
    auto request = session->CreateRequest();
    request->SetMethod(http_client::Method::Get);
    request->SetUri("get/");
    request->SetTimeoutMs(std::chrono::milliseconds(256));
    auto handler = std::make_shared<GetEventHandler>();
    session->SendRequest(handler);

    instrumentation->ReleaseOnStart();
    waiter.join();

    EXPECT_EQ(instrumentation->max_concurrent_count_.load(std::memory_order_acquire), 1);
    EXPECT_EQ(instrumentation->active_count_.load(std::memory_order_acquire), 0);
    EXPECT_EQ(instrumentation->started_count_.load(std::memory_order_acquire),
              instrumentation->ended_count_.load(std::memory_order_acquire));

    session->FinishSession();
    http_client.FinishAllSessions();
  }

  EXPECT_EQ(instrumentation->active_count_.load(std::memory_order_acquire), 0);
}

// Regression test for #4665: a live HTTP request sent during WaitBackgroundThreadExit must still
// complete cleanly, leave zero background threads running on return, and allow client reuse.
TEST_F(BasicCurlHttpTests, WaitBackgroundThreadExitDrainsConcurrentLiveRequestAndAllowsReuse)
{
  received_requests_.clear();
  auto instrumentation = std::make_shared<CountingGatedThreadInstrumentation>();
  instrumentation->gate_on_start_.store(true, std::memory_order_release);

  curl::HttpClient http_client(instrumentation);
  ASSERT_TRUE(http_client.MaybeSpawnBackgroundThread());
  ASSERT_TRUE(instrumentation->WaitForOnStart(std::chrono::seconds(5)));

  std::thread waiter([&http_client]() { http_client.WaitBackgroundThreadExit(); });
  ASSERT_TRUE(WaitUntil(
      [&http_client]() {
        return !http_client::curl::HttpClientTestPeer::HasBackgroundThread(http_client);
      },
      std::chrono::seconds(5)));

  auto session = http_client.CreateSession("http://127.0.0.1:19000");
  auto request = session->CreateRequest();
  request->SetMethod(http_client::Method::Get);
  request->SetUri("get/");
  auto handler = std::make_shared<GetEventHandler>();
  session->SendRequest(handler);

  instrumentation->ReleaseOnStart();
  waiter.join();

  EXPECT_EQ(instrumentation->max_concurrent_count_.load(std::memory_order_acquire), 1);
  EXPECT_EQ(instrumentation->active_count_.load(std::memory_order_acquire), 0);
  EXPECT_EQ(instrumentation->started_count_.load(std::memory_order_acquire),
            instrumentation->ended_count_.load(std::memory_order_acquire));

  session->FinishSession();
  EXPECT_TRUE(handler->is_called_.load(std::memory_order_acquire));
  EXPECT_TRUE(handler->got_response_.load(std::memory_order_acquire));

  // Verify the HttpClient remains reusable after WaitBackgroundThreadExit().
  auto session2 = http_client.CreateSession("http://127.0.0.1:19000");
  auto request2 = session2->CreateRequest();
  request2->SetMethod(http_client::Method::Get);
  request2->SetUri("get/");
  auto handler2 = std::make_shared<GetEventHandler>();
  session2->SendRequest(handler2);
  session2->FinishSession();
  EXPECT_TRUE(handler2->is_called_.load(std::memory_order_acquire));
  EXPECT_TRUE(handler2->got_response_.load(std::memory_order_acquire));

  http_client.WaitBackgroundThreadExit();
  EXPECT_EQ(instrumentation->max_concurrent_count_.load(std::memory_order_acquire), 1);
  EXPECT_EQ(instrumentation->active_count_.load(std::memory_order_acquire), 0);
}

// Regression test for #4665: a request queued while the background thread is already inside OnEnd()
// (after its final pending-queue check) must not be orphaned when WaitBackgroundThreadExit returns.
TEST_F(BasicCurlHttpTests, WaitBackgroundThreadExitDrainsSessionQueuedDuringOnEnd)
{
  received_requests_.clear();
  auto instrumentation = std::make_shared<CountingGatedThreadInstrumentation>();
  instrumentation->gate_on_end_.store(true, std::memory_order_release);

  curl::HttpClient http_client(instrumentation);
  http_client.SetBackgroundWaitFor(std::chrono::milliseconds(0));
  ASSERT_TRUE(http_client.MaybeSpawnBackgroundThread());
  ASSERT_TRUE(instrumentation->WaitForOnEnd(std::chrono::seconds(5)));

  auto session = http_client.CreateSession("http://127.0.0.1:19000");
  auto request = session->CreateRequest();
  request->SetMethod(http_client::Method::Get);
  request->SetUri("get/");
  auto handler = std::make_shared<GetEventHandler>();

  // SendRequest queues session_id into pending_to_add_session_ids_ immediately, then blocks
  // on background_thread_m_ which the exiting thread holds during OnEnd().
  std::thread sender([&session, &handler]() { session->SendRequest(handler); });
  ASSERT_TRUE(WaitUntil(
      [&http_client]() {
        return http_client::curl::HttpClientTestPeer::HasPendingAddSession(http_client);
      },
      std::chrono::seconds(5)));

  std::thread waiter([&http_client]() { http_client.WaitBackgroundThreadExit(); });
  instrumentation->ReleaseOnEnd();

  sender.join();
  waiter.join();

  EXPECT_EQ(instrumentation->max_concurrent_count_.load(std::memory_order_acquire), 1);
  EXPECT_EQ(instrumentation->active_count_.load(std::memory_order_acquire), 0);

  session->FinishSession();
  EXPECT_TRUE(handler->is_called_.load(std::memory_order_acquire));
  EXPECT_TRUE(handler->got_response_.load(std::memory_order_acquire));
}
#endif  // ENABLE_THREAD_INSTRUMENTATION_PREVIEW

// Multi-threaded stress test (runs in all builds, with or without ThreadInstrumentation):
// concurrent senders and concurrent WaitBackgroundThreadExit() callers must not race, deadlock,
// spawn concurrent background IO threads, or orphan requests.
TEST_F(BasicCurlHttpTests, WaitBackgroundThreadExitConcurrentSendAndWaitStress)
{
  received_requests_.clear();
#ifdef ENABLE_THREAD_INSTRUMENTATION_PREVIEW
  auto instrumentation = std::make_shared<CountingGatedThreadInstrumentation>();
  curl::HttpClient http_client(instrumentation);
#else
  curl::HttpClient http_client;
#endif
  http_client.SetBackgroundWaitFor(std::chrono::milliseconds(5));

  constexpr int kSenderThreads     = 4;
  constexpr int kRequestsPerSender = 6;
  constexpr int kWaiterThreads     = 2;
  constexpr int kWaitsPerWaiter    = 6;

  std::vector<std::shared_ptr<GetEventHandler>> all_handlers(kSenderThreads * kRequestsPerSender);

  // Each sender finishes one request before starting the next so at most kSenderThreads (4)
  // connections are in flight at once, staying well under HttpServer's listen(10) backlog while
  // still exercising repeated SendRequest/FinishSession/WaitBackgroundThreadExit interleavings.
  std::vector<std::thread> senders;
  senders.reserve(kSenderThreads);
  for (int t = 0; t < kSenderThreads; ++t)
  {
    senders.emplace_back([&, t]() {
      for (int i = 0; i < kRequestsPerSender; ++i)
      {
        const int idx = t * kRequestsPerSender + i;
        auto session  = http_client.CreateSession("http://127.0.0.1:19000");
        auto request  = session->CreateRequest();
        request->SetMethod(http_client::Method::Get);
        request->SetUri("get/");
        auto handler      = std::make_shared<GetEventHandler>();
        all_handlers[idx] = handler;
        session->SendRequest(handler);
        session->FinishSession();
      }
    });
  }

  std::vector<std::thread> waiters;
  waiters.reserve(kWaiterThreads);
  for (int w = 0; w < kWaiterThreads; ++w)
  {
    waiters.emplace_back([&]() {
      for (int i = 0; i < kWaitsPerWaiter; ++i)
      {
        http_client.WaitBackgroundThreadExit();
      }
    });
  }

  for (auto &t : senders)
  {
    t.join();
  }
  for (auto &w : waiters)
  {
    w.join();
  }

  for (size_t i = 0; i < all_handlers.size(); ++i)
  {
    ASSERT_TRUE(all_handlers[i] != nullptr);
    EXPECT_TRUE(all_handlers[i]->is_called_.load(std::memory_order_acquire));
    EXPECT_TRUE(all_handlers[i]->got_response_.load(std::memory_order_acquire));
  }

  http_client.WaitBackgroundThreadExit();

#ifdef ENABLE_THREAD_INSTRUMENTATION_PREVIEW
  EXPECT_LE(instrumentation->max_concurrent_count_.load(std::memory_order_acquire), 1);
  EXPECT_EQ(instrumentation->active_count_.load(std::memory_order_acquire), 0);
  EXPECT_EQ(instrumentation->started_count_.load(std::memory_order_acquire),
            instrumentation->ended_count_.load(std::memory_order_acquire));
#endif
}

// Regression test for review feedback on #4841: if is_shutdown_ is already true before
// WaitBackgroundThreadExit() is called, it must return promptly without looping indefinitely
// and without clearing is_shutdown_.
TEST_F(BasicCurlHttpTests, WaitBackgroundThreadExitReturnsWhenAlreadyShutdown)
{
  // Case 1: is_shutdown_ already true with no background thread running.
  {
    curl::HttpClient http_client;
    http_client::curl::HttpClientTestPeer::SetShutdown(http_client, true);

    const auto started_at = std::chrono::steady_clock::now();
    http_client.WaitBackgroundThreadExit();
    const auto elapsed = std::chrono::steady_clock::now() - started_at;

    EXPECT_LT(elapsed, std::chrono::seconds(2));
    EXPECT_TRUE(http_client::curl::HttpClientTestPeer::IsShutdown(http_client));
    EXPECT_FALSE(http_client::curl::HttpClientTestPeer::HasBackgroundThread(http_client));
  }

  // Case 2: is_shutdown_ already true while a background thread is still running.
  {
    curl::HttpClient http_client;
    ASSERT_TRUE(http_client.MaybeSpawnBackgroundThread());
    http_client::curl::HttpClientTestPeer::SetShutdown(http_client, true);

    const auto started_at = std::chrono::steady_clock::now();
    http_client.WaitBackgroundThreadExit();
    const auto elapsed = std::chrono::steady_clock::now() - started_at;

    EXPECT_LT(elapsed, std::chrono::seconds(2));
    EXPECT_TRUE(http_client::curl::HttpClientTestPeer::IsShutdown(http_client));
    EXPECT_FALSE(http_client::curl::HttpClientTestPeer::HasBackgroundThread(http_client));
  }
}

#ifdef ENABLE_THREAD_INSTRUMENTATION_PREVIEW
// Regression test: when is_shutdown_ is already true while a background thread is still running,
// concurrent WaitBackgroundThreadExit() callers must both wait until the running thread has
// actually exited (and neither may spawn drain threads or clear is_shutdown_).
TEST_F(BasicCurlHttpTests, WaitBackgroundThreadExitConcurrentWaitersWhenAlreadyShutdown)
{
  auto instrumentation = std::make_shared<CountingGatedThreadInstrumentation>();
  instrumentation->gate_on_start_.store(true, std::memory_order_release);

  curl::HttpClient http_client(instrumentation);
  ASSERT_TRUE(http_client.MaybeSpawnBackgroundThread());
  ASSERT_TRUE(instrumentation->WaitForOnStart(std::chrono::seconds(5)));

  http_client::curl::HttpClientTestPeer::SetShutdown(http_client, true);

  std::thread waiter1([&http_client]() { http_client.WaitBackgroundThreadExit(); });
  ASSERT_TRUE(WaitUntil(
      [&http_client]() {
        return !http_client::curl::HttpClientTestPeer::HasBackgroundThread(http_client);
      },
      std::chrono::seconds(5)));

  std::atomic<bool> waiter2_entered{false};
  std::atomic<bool> waiter2_returned{false};
  std::thread waiter2([&]() {
    waiter2_entered.store(true, std::memory_order_release);
    http_client.WaitBackgroundThreadExit();
    waiter2_returned.store(true, std::memory_order_release);
  });

  ASSERT_TRUE(
      WaitUntil([&waiter2_entered]() { return waiter2_entered.load(std::memory_order_acquire); },
                std::chrono::seconds(5)));
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  EXPECT_FALSE(waiter2_returned.load(std::memory_order_acquire));
  EXPECT_EQ(instrumentation->active_count_.load(std::memory_order_acquire), 1);

  instrumentation->ReleaseOnStart();
  waiter1.join();
  waiter2.join();

  EXPECT_TRUE(waiter2_returned.load(std::memory_order_acquire));
  EXPECT_EQ(instrumentation->started_count_.load(std::memory_order_acquire), 1);
  EXPECT_EQ(instrumentation->ended_count_.load(std::memory_order_acquire), 1);
  EXPECT_EQ(instrumentation->active_count_.load(std::memory_order_acquire), 0);
  EXPECT_TRUE(http_client::curl::HttpClientTestPeer::IsShutdown(http_client));
  EXPECT_FALSE(http_client::curl::HttpClientTestPeer::HasBackgroundThread(http_client));
}

class DeferredSelfWaitInstrumentation : public opentelemetry::sdk::common::ThreadInstrumentation
{
public:
  void SetClient(curl::HttpClient *client) { client_.store(client, std::memory_order_release); }

  void OnStart() override
  {
    auto *client = client_.load(std::memory_order_acquire);
    if (client != nullptr && !called_.exchange(true, std::memory_order_acq_rel))
    {
      client->WaitBackgroundThreadExit();
      completed_.store(true, std::memory_order_release);
    }
  }

  std::atomic<bool> called_{false};
  std::atomic<bool> completed_{false};

private:
  std::atomic<curl::HttpClient *> client_{nullptr};
};

// Edge-case test: calling WaitBackgroundThreadExit() from the background thread itself must not
// deadlock, throw std::system_error, or leave the thread unjoinable for teardown.
TEST_F(BasicCurlHttpTests, WaitBackgroundThreadExitFromBackgroundThreadDoesNotDeadlock)
{
  auto inst = std::make_shared<DeferredSelfWaitInstrumentation>();
  curl::HttpClient http_client(inst);
  inst->SetClient(&http_client);

  ASSERT_TRUE(http_client.MaybeSpawnBackgroundThread());
  ASSERT_TRUE(WaitUntil([&inst]() { return inst->completed_.load(std::memory_order_acquire); },
                        std::chrono::seconds(5)));

  http_client.WaitBackgroundThreadExit();
  EXPECT_FALSE(http_client::curl::HttpClientTestPeer::HasBackgroundThread(http_client));
}
#endif  // ENABLE_THREAD_INSTRUMENTATION_PREVIEW

}  // namespace
