// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>
#include <atomic>
#include <cstddef>  // IWYU pragma: keep
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <new>
#include <string>

#include "opentelemetry/ext/http/client/curl/http_client_curl.h"
#include "opentelemetry/ext/http/client/curl/http_operation_curl.h"
#include "opentelemetry/ext/http/client/http_client.h"
#include "opentelemetry/nostd/string_view.h"
#include "opentelemetry/version.h"

#if OPENTELEMETRY_HAVE_EXCEPTIONS
OPENTELEMETRY_BEGIN_NAMESPACE
namespace ext
{
namespace http
{
namespace client
{
namespace curl
{
class HttpOperationTestPeer
{
public:
  static bool HasCurlResources(const HttpOperation &operation)
  {
    return operation.curl_resource_.easy_handle != nullptr ||
           operation.curl_resource_.headers_chunk != nullptr;
  }
};
}  // namespace curl
}  // namespace client
}  // namespace http
}  // namespace ext
OPENTELEMETRY_END_NAMESPACE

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

namespace curl        = opentelemetry::ext::http::client::curl;
namespace http_client = opentelemetry::ext::http::client;
namespace nostd       = opentelemetry::nostd;

namespace
{
class RecordingHandler : public http_client::EventHandler
{
public:
  explicit RecordingHandler(curl::Session &session) : session_(session) {}

  void OnResponse(http_client::Response & /* response */) noexcept override {}

  void OnEvent(http_client::SessionState state, nostd::string_view reason) noexcept override
  {
    if (state == http_client::SessionState::CreateFailed)
    {
      ++create_failed;
      if (!reason.empty() || session_.IsSessionActive())
      {
        ++unexpected_create_failed;
      }
    }
  }

  std::atomic<int> create_failed{0};
  std::atomic<int> unexpected_create_failed{0};

private:
  curl::Session &session_;
};

// Fails each allocation SendRequest makes on this thread in turn, including the one that starts
// the IO thread. Each must end the request with one CreateFailed instead of terminating.
TEST(CurlAllocationFailure, SendRequestReportsCreateFailed)
{
#  if defined(_ITERATOR_DEBUG_LEVEL) && _ITERATOR_DEBUG_LEVEL > 0
  GTEST_SKIP() << "MSVC debug iterators allocate in noexcept STL moves";
#  else
  std::int64_t failures = 0;
  for (std::int64_t allocation = 0;; ++allocation)
  {
    SCOPED_TRACE(allocation);
    curl::HttpClient client;
    auto session =
        std::static_pointer_cast<curl::Session>(client.CreateSession("http://127.0.0.1:19000"));
    session->CreateRequest()->SetUri("get/");
    auto handler = std::make_shared<RecordingHandler>(*session);

    allocation_failed          = false;
    allocations_before_failure = allocation;
    session->SendRequest(handler);
    allocations_before_failure = -1;

    if (!allocation_failed)
    {
      EXPECT_EQ(0, handler->create_failed.load());
      session->CancelSession();
      session->FinishSession();
      break;
    }

    ++failures;
    EXPECT_EQ(1, handler->create_failed.load());
    EXPECT_EQ(0, handler->unexpected_create_failed.load());
    EXPECT_FALSE(session->IsSessionActive());
    if (session->GetOperation())
    {
      EXPECT_FALSE(curl::HttpOperationTestPeer::HasCurlResources(*session->GetOperation()));
    }
    // Returns rather than waiting for a transfer that was never handed to the IO thread.
    session->FinishSession();
  }
  EXPECT_GT(failures, 0);
#  endif
}
}  // namespace
#endif  // OPENTELEMETRY_HAVE_EXCEPTIONS
