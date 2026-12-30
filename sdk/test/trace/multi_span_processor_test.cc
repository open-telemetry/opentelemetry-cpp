// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>
#include <chrono>
#include <initializer_list>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "opentelemetry/sdk/trace/multi_span_processor.h"
#include "opentelemetry/sdk/trace/processor.h"
#include "opentelemetry/sdk/trace/recordable.h"
#include "opentelemetry/sdk/trace/span_data.h"

using namespace opentelemetry::sdk::trace;
using opentelemetry::trace::SpanContext;

namespace
{

// A processor whose ForceFlush/Shutdown outcome is fixed at construction.
class FixedResultProcessor final : public SpanProcessor
{
public:
  explicit FixedResultProcessor(bool result) : result_(result) {}

  std::unique_ptr<Recordable> MakeRecordable() noexcept override
  {
    return std::unique_ptr<Recordable>(new SpanData());
  }

  void OnStart(Recordable & /* span */, const SpanContext & /* parent_context */) noexcept override
  {}

  void OnEnd(std::unique_ptr<Recordable> &&span) noexcept override
  {
    auto ignored = std::move(span);
    static_cast<void>(ignored);
  }

  bool ForceFlush(std::chrono::microseconds /* timeout */) noexcept override { return result_; }

  bool Shutdown(std::chrono::microseconds /* timeout */) noexcept override { return result_; }

private:
  bool result_;
};

// Records the timeout of each ForceFlush/Shutdown call, then blocks for a fixed time.
class TimeoutRecordingProcessor final : public SpanProcessor
{
public:
  TimeoutRecordingProcessor(std::vector<std::chrono::microseconds> &timeouts,
                            std::chrono::microseconds block_for)
      : timeouts_(timeouts), block_for_(block_for)
  {}

  std::unique_ptr<Recordable> MakeRecordable() noexcept override
  {
    return std::unique_ptr<Recordable>(new SpanData());
  }

  void OnStart(Recordable & /* span */, const SpanContext & /* parent_context */) noexcept override
  {}

  void OnEnd(std::unique_ptr<Recordable> &&span) noexcept override
  {
    auto ignored = std::move(span);
    static_cast<void>(ignored);
  }

  bool ForceFlush(std::chrono::microseconds timeout) noexcept override { return Record(timeout); }

  bool Shutdown(std::chrono::microseconds timeout) noexcept override { return Record(timeout); }

private:
  bool Record(std::chrono::microseconds timeout) noexcept
  {
    timeouts_.push_back(timeout);
    std::this_thread::sleep_for(block_for_);
    return true;
  }

  std::vector<std::chrono::microseconds> &timeouts_;
  std::chrono::microseconds block_for_;
};

using TimeoutMethod = bool (SpanProcessor::*)(std::chrono::microseconds);

// Calls method on a MultiSpanProcessor and returns the timeout each of its three children got.
std::vector<std::chrono::microseconds> GetChildTimeouts(TimeoutMethod method,
                                                        std::chrono::microseconds timeout,
                                                        std::chrono::microseconds block_for)
{
  std::vector<std::chrono::microseconds> timeouts;
  std::vector<std::unique_ptr<SpanProcessor>> processors;
  for (int i = 0; i < 3; i++)
  {
    processors.emplace_back(new TimeoutRecordingProcessor(timeouts, block_for));
  }
  MultiSpanProcessor multi_processor(std::move(processors));
  (static_cast<SpanProcessor &>(multi_processor).*method)(timeout);
  // The destructor shuts the children down again, so copy the result before that.
  return std::vector<std::chrono::microseconds>(timeouts);
}

std::unique_ptr<SpanProcessor> MakeMultiProcessor(bool first, bool second)
{
  std::vector<std::unique_ptr<SpanProcessor>> processors;
  processors.emplace_back(new FixedResultProcessor(first));
  processors.emplace_back(new FixedResultProcessor(second));
  return std::unique_ptr<SpanProcessor>(new MultiSpanProcessor(std::move(processors)));
}

TEST(MultiSpanProcessorTest, ForceFlushFailsWhenAnyChildFails)
{
  EXPECT_TRUE(MakeMultiProcessor(true, true)->ForceFlush());

  EXPECT_FALSE(MakeMultiProcessor(true, false)->ForceFlush());
  EXPECT_FALSE(MakeMultiProcessor(false, true)->ForceFlush());
}

TEST(MultiSpanProcessorTest, ShutdownFailsWhenAnyChildFails)
{
  EXPECT_TRUE(MakeMultiProcessor(true, true)->Shutdown());

  EXPECT_FALSE(MakeMultiProcessor(true, false)->Shutdown());
  EXPECT_FALSE(MakeMultiProcessor(false, true)->Shutdown());
}

TEST(MultiSpanProcessorTest, ChildrenShareTheTimeout)
{
  const std::chrono::microseconds timeout   = std::chrono::minutes(1);
  const std::chrono::microseconds block_for = std::chrono::milliseconds(5);

  for (TimeoutMethod method : {&SpanProcessor::ForceFlush, &SpanProcessor::Shutdown})
  {
    const auto timeouts = GetChildTimeouts(method, timeout, block_for);
    ASSERT_EQ(timeouts.size(), 3U);
    EXPECT_EQ(timeouts[0], timeout);
    EXPECT_LE(timeouts[1], timeout - block_for);
    EXPECT_LE(timeouts[2], timeout - 2 * block_for);
    EXPECT_GT(timeouts[2], std::chrono::microseconds(1));
  }
}

// Zero means "no timeout" to some processors, so a used-up timeout must not reach it.
TEST(MultiSpanProcessorTest, UsedUpTimeoutStaysPositive)
{
  const std::chrono::microseconds timeout = std::chrono::milliseconds(1);

  for (TimeoutMethod method : {&SpanProcessor::ForceFlush, &SpanProcessor::Shutdown})
  {
    const auto timeouts = GetChildTimeouts(method, timeout, 5 * timeout);
    ASSERT_EQ(timeouts.size(), 3U);
    EXPECT_EQ(timeouts[0], timeout);
    EXPECT_EQ(timeouts[1], std::chrono::microseconds(1));
    EXPECT_EQ(timeouts[2], std::chrono::microseconds(1));
  }
}

TEST(MultiSpanProcessorTest, NoTimeoutIsPassedOnUnchanged)
{
  for (TimeoutMethod method : {&SpanProcessor::ForceFlush, &SpanProcessor::Shutdown})
  {
    for (auto timeout : {(std::chrono::microseconds::max)(), std::chrono::microseconds::zero()})
    {
      EXPECT_EQ(GetChildTimeouts(method, timeout, std::chrono::milliseconds(1)),
                std::vector<std::chrono::microseconds>(3, timeout));
    }
  }
}

}  // namespace
