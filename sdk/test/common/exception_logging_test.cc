// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "opentelemetry/common/key_value_iterable.h"
#include "opentelemetry/common/macros.h"
#include "opentelemetry/metrics/async_instruments.h"
#include "opentelemetry/metrics/meter.h"
#include "opentelemetry/metrics/observer_result.h"
#include "opentelemetry/nostd/function_ref.h"
#include "opentelemetry/nostd/shared_ptr.h"
#include "opentelemetry/nostd/variant.h"
#include "opentelemetry/sdk/common/attribute_utils.h"
#include "opentelemetry/sdk/common/global_log_handler.h"
#include "opentelemetry/sdk/metrics/data/metric_data.h"
#include "opentelemetry/sdk/metrics/data/point_data.h"
#include "opentelemetry/sdk/metrics/export/metric_producer.h"
#include "opentelemetry/sdk/metrics/instruments.h"
#include "opentelemetry/sdk/metrics/meter_provider.h"
#include "opentelemetry/sdk/metrics/metric_reader.h"

#if OPENTELEMETRY_HAVE_EXCEPTIONS && OTEL_INTERNAL_LOG_LEVEL >= OTEL_INTERNAL_LOG_LEVEL_ERROR
namespace
{
// Number of allocations that still succeed on this thread, or negative for no limit.
thread_local int remaining_allocations = -1;

// Fails every allocation of the current thread after the first `successes` ones, so code that
// reports the failure runs out of memory as well.
class FailAllocations
{
public:
  explicit FailAllocations(int successes = 0)
      : previous_(std::exchange(remaining_allocations, successes))
  {}
  ~FailAllocations() { remaining_allocations = previous_; }
  FailAllocations(const FailAllocations &)            = delete;
  FailAllocations &operator=(const FailAllocations &) = delete;
  FailAllocations(FailAllocations &&)                 = delete;
  FailAllocations &operator=(FailAllocations &&)      = delete;

private:
  int previous_;
};
}  // namespace

// Keep allocation failure injection in this dedicated test executable.
// Keep the malloc/free implementations out of line to avoid GCC mismatch warnings.
#  if defined(__GNUC__) && !defined(__clang__)
[[gnu::noinline]]
#  endif
void *operator new(std::size_t size)
{
  if (remaining_allocations == 0)
  {
    throw std::bad_alloc();
  }
  if (remaining_allocations > 0)
  {
    --remaining_allocations;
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

namespace
{
namespace metrics_api = opentelemetry::metrics;
namespace metrics_sdk = opentelemetry::sdk::metrics;
using opentelemetry::sdk::common::AttributeMap;
using opentelemetry::sdk::common::internal_log::DefaultLogHandler;
using opentelemetry::sdk::common::internal_log::GlobalLogHandler;
using opentelemetry::sdk::common::internal_log::LogHandler;
using opentelemetry::sdk::common::internal_log::LogLevel;

// Records into fixed storage, so it keeps working while allocations fail.
class FixedStorageLogHandler : public LogHandler
{
public:
  void Handle(LogLevel level,
              const char * /* file */,
              int /* line */,
              const char *msg,
              const AttributeMap & /* attributes */) noexcept override
  {
    ++count;
    last_level = level;
    std::snprintf(last_msg, sizeof(last_msg), "%s", msg);
  }

  int count           = 0;
  LogLevel last_level = LogLevel::None;
  char last_msg[256]  = {0};
};

class ExceptionLogging : public ::testing::Test
{
protected:
  void SetUp() override
  {
    previous_ = GlobalLogHandler::GetLogHandler();
    GlobalLogHandler::SetLogHandler(opentelemetry::nostd::shared_ptr<LogHandler>(handler_));
  }

  void TearDown() override { GlobalLogHandler::SetLogHandler(previous_); }

  // Owned by the global log handler until TearDown().
  FixedStorageLogHandler *handler_ = new FixedStorageLogHandler();
  opentelemetry::nostd::shared_ptr<LogHandler> previous_;
};

class ManualReader : public metrics_sdk::MetricReader
{
public:
  metrics_sdk::AggregationTemporality GetAggregationTemporality(
      metrics_sdk::InstrumentType /* instrument_type */) const noexcept override
  {
    return metrics_sdk::AggregationTemporality::kCumulative;
  }

private:
  bool OnForceFlush(std::chrono::microseconds /* timeout */) noexcept override { return true; }
  bool OnShutDown(std::chrono::microseconds /* timeout */) noexcept override { return true; }
};

// Observes one value, then loses one because it cannot be stored.
// NOLINTNEXTLINE(performance-unnecessary-value-param)
void ObserveWithoutAttributes(metrics_api::ObserverResult result, void * /* state */)
{
  auto &observer = *opentelemetry::nostd::get<
      opentelemetry::nostd::shared_ptr<metrics_api::ObserverResultT<int64_t>>>(result);
  observer.Observe(1, {{"key", "kept"}});
  FailAllocations failure;
  observer.Observe(2);
}

// NOLINTNEXTLINE(performance-unnecessary-value-param)
void ObserveWithAttributes(metrics_api::ObserverResult result, void * /* state */)
{
  auto &observer = *opentelemetry::nostd::get<
      opentelemetry::nostd::shared_ptr<metrics_api::ObserverResultT<int64_t>>>(result);
  observer.Observe(1, {{"key", "kept"}});
  FailAllocations failure;
  observer.Observe(2, opentelemetry::common::NoopKeyValueIterable());
}

void ExpectDroppedMeasurementIsLogged(metrics_api::ObservableCallbackPtr callback,
                                      const FixedStorageLogHandler &handler)
{
  auto reader = std::make_shared<ManualReader>();
  metrics_sdk::MeterProvider provider;
  provider.AddMetricReader(reader);
  auto gauge = provider.GetMeter("meter")->CreateInt64ObservableGauge("gauge");
  gauge->AddCallback(callback, nullptr);

  std::size_t metric_count = 0;
  reader->Collect([&](metrics_sdk::ResourceMetrics &data) {
    for (const auto &scope : data.scope_metric_data_)
    {
      for (const auto &metric : scope.metric_data_)
      {
        ++metric_count;
        // The other measurement of the same callback is still collected.
        EXPECT_EQ(metric.point_data_attr_.size(), 1u);
        const auto &point = opentelemetry::nostd::get<metrics_sdk::LastValuePointData>(
            metric.point_data_attr_.at(0).point_data);
        EXPECT_EQ(opentelemetry::nostd::get<int64_t>(point.value_), 1);
      }
    }
    return true;
  });
  EXPECT_EQ(metric_count, 1u);

  EXPECT_EQ(handler.count, 1);
  EXPECT_EQ(handler.last_level, LogLevel::Error);
  const std::string msg = handler.last_msg;
  EXPECT_NE(msg.find("[ObserverResult] Observe failed, measurement dropped"), std::string::npos)
      << msg;
  EXPECT_NE(msg.find(std::bad_alloc().what()), std::string::npos) << msg;
}

TEST_F(ExceptionLogging, DroppedMeasurementIsLogged)
{
  ExpectDroppedMeasurementIsLogged(ObserveWithoutAttributes, *handler_);
}

TEST_F(ExceptionLogging, DroppedMeasurementWithAttributesIsLogged)
{
  ExpectDroppedMeasurementIsLogged(ObserveWithAttributes, *handler_);
}

// The threadsafe style runs the statement in a new process, where nothing has logged yet.
TEST(LogExceptionDeathTest, FirstUseWithoutMemoryDoesNotTerminate)
{
  GTEST_FLAG_SET(death_test_style, "threadsafe");
  EXPECT_EXIT(
      {
        {
          FailAllocations failure;
          OTEL_INTERNAL_LOG_EXCEPTION("context", "what");
        }
        std::_Exit(0);
      },
      ::testing::ExitedWithCode(0), "");
}

// The debug mode of the MSVC standard library allocates in noexcept string constructors, so it
// terminates before the handler can catch anything.
#  if !defined(_ITERATOR_DEBUG_LEVEL) || _ITERATOR_DEBUG_LEVEL == 0
TEST(DefaultLogHandler, MessageIsWrittenWhenAllocationsFail)
{
  DefaultLogHandler handler;
  const AttributeMap attributes;

  // Fail while formatting the message, and also while copying the formatted message.
  for (int successes = 0; successes < 4; ++successes)
  {
    SCOPED_TRACE(successes);
    ::testing::internal::CaptureStderr();
    {
      FailAllocations failure(successes);
      handler.Handle(LogLevel::Error, "file.cc", 42, "message", attributes);
    }
    const std::string output = ::testing::internal::GetCapturedStderr();
    EXPECT_NE(output.find("File: file.cc:42 message\n"), std::string::npos) << output;
  }
}
#  endif
}  // namespace
#endif
