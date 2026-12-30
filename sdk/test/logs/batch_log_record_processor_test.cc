// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "opentelemetry/common/attribute_value.h"
#include "opentelemetry/common/timestamp.h"
#include "opentelemetry/nostd/span.h"
#include "opentelemetry/nostd/string_view.h"
#include "opentelemetry/nostd/variant.h"
#include "opentelemetry/sdk/common/exporter_utils.h"
#include "opentelemetry/sdk/common/global_log_handler.h"
#include "opentelemetry/sdk/logs/batch_log_record_processor.h"
#include "opentelemetry/sdk/logs/batch_log_record_processor_options.h"
#include "opentelemetry/sdk/logs/batch_log_record_processor_runtime_options.h"
#include "opentelemetry/sdk/logs/exporter.h"
#include "opentelemetry/sdk/logs/processor.h"
#include "opentelemetry/sdk/logs/recordable.h"
#include "opentelemetry/test_common/sdk/common/scoped_test_log_handler.h"

#if defined(_MSC_VER)
#  include "opentelemetry/sdk/common/env_variables.h"
using opentelemetry::sdk::common::setenv;
using opentelemetry::sdk::common::unsetenv;
#endif

using namespace opentelemetry::sdk::logs;
using namespace opentelemetry::sdk::common;

namespace nostd = opentelemetry::nostd;

namespace
{

class MockLogRecordable final : public opentelemetry::sdk::logs::Recordable
{
public:
  void SetTimestamp(opentelemetry::common::SystemTimestamp) noexcept override {}

  void SetObservedTimestamp(opentelemetry::common::SystemTimestamp) noexcept override {}

  void SetSeverity(opentelemetry::logs::Severity) noexcept override {}

  nostd::string_view GetBody() const noexcept { return body_; }

  void SetBody(const opentelemetry::common::AttributeValue &message) noexcept override
  {
    if (nostd::holds_alternative<const char *>(message))
    {
      body_ = nostd::get<const char *>(message);
    }
    else if (nostd::holds_alternative<nostd::string_view>(message))
    {
      body_ = static_cast<std::string>(nostd::get<nostd::string_view>(message));
    }
  }

  void SetBody(const std::string &message) noexcept { body_ = message; }

  void SetEventId(int64_t, nostd::string_view) noexcept override {}

  void SetTraceId(const opentelemetry::trace::TraceId &) noexcept override {}

  void SetSpanId(const opentelemetry::trace::SpanId &) noexcept override {}

  void SetTraceFlags(const opentelemetry::trace::TraceFlags &) noexcept override {}

  void SetAttribute(nostd::string_view,
                    const opentelemetry::common::AttributeValue &) noexcept override
  {}

  void SetResource(const opentelemetry::sdk::resource::Resource &) noexcept override {}

  void SetInstrumentationScope(
      const opentelemetry::sdk::instrumentationscope::InstrumentationScope &) noexcept override
  {}

private:
  std::string body_;
};

/**
 * A sample log exporter
 * for testing the batch log processor
 */
class MockLogExporter final : public LogRecordExporter
{
public:
  MockLogExporter(std::shared_ptr<std::vector<std::unique_ptr<MockLogRecordable>>> logs_received,
                  std::shared_ptr<std::atomic<std::size_t>> force_flush_counter,
                  std::shared_ptr<std::atomic<bool>> is_shutdown,
                  std::shared_ptr<std::atomic<bool>> is_export_completed,
                  const std::chrono::milliseconds export_delay = std::chrono::milliseconds(0))
      : logs_received_(std::move(logs_received)),
        force_flush_counter_(std::move(force_flush_counter)),
        is_shutdown_(std::move(is_shutdown)),
        is_export_completed_(std::move(is_export_completed)),
        export_delay_(export_delay)
  {}

  std::unique_ptr<Recordable> MakeRecordable() noexcept override
  {
    return std::unique_ptr<Recordable>(new MockLogRecordable());
  }

  // Export method stores the logs received into a shared list of record names
  ExportResult Export(
      const opentelemetry::nostd::span<std::unique_ptr<Recordable>> &records) noexcept override
  {
    *is_export_completed_ = false;  // Meant exclusively to test scheduled_delay_millis

    for (auto &record : records)
    {
      auto log =
          std::unique_ptr<MockLogRecordable>(static_cast<MockLogRecordable *>(record.release()));
      if (log != nullptr)
      {
        logs_received_->push_back(std::move(log));
      }
    }

    if (export_delay_ > std::chrono::milliseconds::zero())
    {
      std::this_thread::sleep_for(export_delay_);
    }

    *is_export_completed_ = true;
    return ExportResult::kSuccess;
  }

  bool ForceFlush(std::chrono::microseconds /* timeout */) noexcept override
  {
    ++(*force_flush_counter_);
    return true;
  }

  // toggles the boolean flag marking this exporter as shut down
  bool Shutdown(std::chrono::microseconds timeout) noexcept override
  {
    shutdown_timeout_ = timeout;
    *is_shutdown_     = true;
    return true;
  }

  std::chrono::microseconds GetShutdownTimeout() const noexcept { return shutdown_timeout_; }

private:
  std::shared_ptr<std::vector<std::unique_ptr<MockLogRecordable>>> logs_received_;
  std::shared_ptr<std::atomic<std::size_t>> force_flush_counter_;
  std::shared_ptr<std::atomic<bool>> is_shutdown_;
  std::shared_ptr<std::atomic<bool>> is_export_completed_;
  std::chrono::milliseconds export_delay_;
  std::chrono::microseconds shutdown_timeout_{std::chrono::microseconds::zero()};
};

class BlockingMockLogExporter final : public LogRecordExporter
{
public:
  BlockingMockLogExporter(
      std::shared_ptr<std::vector<std::size_t>> batch_sizes,
      std::shared_ptr<std::atomic<std::size_t>> logs_received_count,
      std::shared_ptr<std::atomic<bool>> is_shutdown,
      const std::chrono::milliseconds export_delay = std::chrono::milliseconds(0),
      std::shared_ptr<std::atomic<std::size_t>> export_call_count =
          std::shared_ptr<std::atomic<std::size_t>>(new std::atomic<std::size_t>(0)),
      std::shared_ptr<std::atomic<std::size_t>> force_flush_counter =
          std::shared_ptr<std::atomic<std::size_t>>(new std::atomic<std::size_t>(0)))
      : batch_sizes_(std::move(batch_sizes)),
        logs_received_count_(std::move(logs_received_count)),
        is_shutdown_(std::move(is_shutdown)),
        force_flush_counter_(std::move(force_flush_counter)),
        export_call_count_(std::move(export_call_count)),
        export_delay_(export_delay)
  {}

  std::unique_ptr<Recordable> MakeRecordable() noexcept override
  {
    return std::unique_ptr<Recordable>(new (std::nothrow) MockLogRecordable());
  }

  ExportResult Export(
      const opentelemetry::nostd::span<std::unique_ptr<Recordable>> &records) noexcept override
  {
    if (export_delay_ > std::chrono::milliseconds::zero())
    {
      std::this_thread::sleep_for(export_delay_);
    }

    {
      std::lock_guard<std::mutex> lock(mutex_);
      batch_sizes_->push_back(records.size());
      logs_received_count_->fetch_add(records.size());
      export_call_count_->fetch_add(1);
    }

    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [this] { return !block_export_.load(); });
    lock.unlock();

    for (auto &record : records)
    {
      record.reset();
    }

    return ExportResult::kSuccess;
  }

  bool ForceFlush(std::chrono::microseconds /* timeout */) noexcept override
  {
    force_flush_counter_->fetch_add(1);
    return true;
  }

  bool Shutdown(std::chrono::microseconds /* timeout */) noexcept override
  {
    is_shutdown_->store(true);
    return true;
  }

  void SetBlock(bool block)
  {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      block_export_.store(block);
    }
    if (!block)
    {
      cv_.notify_all();
    }
  }

  std::vector<std::size_t> GetBatchSizes() const
  {
    std::lock_guard<std::mutex> lock(mutex_);
    return *batch_sizes_;
  }

private:
  std::shared_ptr<std::vector<std::size_t>> batch_sizes_;
  std::shared_ptr<std::atomic<std::size_t>> logs_received_count_;
  std::shared_ptr<std::atomic<bool>> is_shutdown_;
  std::shared_ptr<std::atomic<std::size_t>> force_flush_counter_;
  std::shared_ptr<std::atomic<std::size_t>> export_call_count_;

  mutable std::mutex mutex_;
  std::condition_variable cv_;
  std::atomic<bool> block_export_{false};
  std::chrono::milliseconds export_delay_;
};

void EmitLogs(const std::shared_ptr<LogRecordProcessor> &processor, int num_logs)
{
  for (int i = 0; i < num_logs; ++i)
  {
    auto log = processor->MakeRecordable();
    static_cast<MockLogRecordable *>(log.get())->SetBody("Log" + std::to_string(i));
    processor->OnEmit(std::move(log));
  }
}

bool WaitForExportCalls(const std::shared_ptr<std::atomic<std::size_t>> &export_call_count,
                        std::size_t expected_calls,
                        std::chrono::milliseconds timeout = std::chrono::milliseconds(10000))
{
  auto start = std::chrono::steady_clock::now();
  while (export_call_count->load() < expected_calls &&
         std::chrono::steady_clock::now() - start < timeout)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return export_call_count->load() >= expected_calls;
}

/**
 * A fixture class for testing the BatchLogRecordProcessor class that uses the TestExporter defined
 * above.
 */
class BatchLogRecordProcessorTest : public testing::Test  // ::testing::Test
{
public:
  // returns a batch log processor that received a batch of log records, a shared pointer to a
  // is_shutdown flag, and the processor configuration options (default if unspecified)
  std::shared_ptr<LogRecordProcessor> GetMockProcessor(
      std::shared_ptr<std::vector<std::unique_ptr<MockLogRecordable>>> logs_received,
      std::shared_ptr<std::atomic<std::size_t>> force_flush_counter,
      std::shared_ptr<std::atomic<bool>> is_shutdown,
      std::shared_ptr<std::atomic<bool>> is_export_completed =
          std::shared_ptr<std::atomic<bool>>(new std::atomic<bool>(false)),
      const std::chrono::milliseconds export_delay           = std::chrono::milliseconds(0),
      const std::chrono::milliseconds scheduled_delay_millis = std::chrono::milliseconds(5000),
      const size_t max_queue_size                            = 2048,
      const size_t max_export_batch_size                     = 512)
  {
    return std::shared_ptr<LogRecordProcessor>(new BatchLogRecordProcessor(
        std::unique_ptr<LogRecordExporter>(new MockLogExporter(
            std::move(logs_received), std::move(force_flush_counter), std::move(is_shutdown),
            std::move(is_export_completed), export_delay)),
        max_queue_size, scheduled_delay_millis, max_export_batch_size));
  }

  std::shared_ptr<LogRecordProcessor> GetProcessor(std::unique_ptr<LogRecordExporter> &&exporter,
                                                   const BatchLogRecordProcessorOptions &options)
  {
    return std::shared_ptr<LogRecordProcessor>(
        new BatchLogRecordProcessor(std::move(exporter), options));
  }
};

#if OTEL_INTERNAL_LOG_LEVEL >= OTEL_INTERNAL_LOG_LEVEL_WARN
class BatchLogRecordProcessorClampTest : public testing::TestWithParam<int>
{
protected:
  std::unique_ptr<BatchLogRecordProcessor> MakeProcessor(size_t max_queue_size,
                                                         size_t max_export_batch_size)
  {
    auto exporter = std::make_unique<BlockingMockLogExporter>(
        std::make_shared<std::vector<std::size_t>>(), std::make_shared<std::atomic<std::size_t>>(0),
        std::make_shared<std::atomic<bool>>(false));

    BatchLogRecordProcessorOptions options;
    options.max_queue_size        = max_queue_size;
    options.max_export_batch_size = max_export_batch_size;
    options.schedule_delay_millis = std::chrono::milliseconds(10000);

    switch (GetParam())
    {
      case 0:
        return std::make_unique<BatchLogRecordProcessor>(std::move(exporter), max_queue_size,
                                                         options.schedule_delay_millis,
                                                         max_export_batch_size);
      case 1:
        return std::make_unique<BatchLogRecordProcessor>(std::move(exporter), options);
      default:
        return std::make_unique<BatchLogRecordProcessor>(std::move(exporter), options,
                                                         BatchLogRecordProcessorRuntimeOptions());
    }
  }
};

TEST_P(BatchLogRecordProcessorClampTest, TestMaxExportBatchSizeClampLogsWarningOnce)
{
  opentelemetry::test_common::ScopedTestLogHandler log_handler(internal_log::LogLevel::Warning);
  auto batch_processor = MakeProcessor(256, 512);
  EXPECT_TRUE(batch_processor->Shutdown());

  const auto entries = log_handler.Drain();
  EXPECT_EQ(1u, entries.size());
  EXPECT_EQ(1,
            std::count_if(entries.begin(), entries.end(),
                          [](const opentelemetry::test_common::ScopedTestLogHandler::Entry &entry) {
                            return entry.level == internal_log::LogLevel::Warning &&
                                   entry.msg ==
                                       "[BatchLogRecordProcessor] max_export_batch_size (512) is "
                                       "larger than max_queue_size (256), using 256.";
                          }));
}

TEST_P(BatchLogRecordProcessorClampTest, TestValidMaxExportBatchSizeDoesNotLogWarning)
{
  for (size_t batch_size : {128u, 256u})
  {
    SCOPED_TRACE(batch_size);
    opentelemetry::test_common::ScopedTestLogHandler log_handler(internal_log::LogLevel::Warning);
    auto batch_processor = MakeProcessor(256, batch_size);
    EXPECT_TRUE(batch_processor->Shutdown());
    EXPECT_TRUE(log_handler.Drain().empty());
  }
}

TEST_P(BatchLogRecordProcessorClampTest, TestZeroMaxQueueSizeDoesNotLogWarning)
{
  opentelemetry::test_common::ScopedTestLogHandler log_handler(internal_log::LogLevel::Warning);
  auto batch_processor = MakeProcessor(0, 512);
  EXPECT_TRUE(batch_processor->Shutdown());
  EXPECT_TRUE(log_handler.Drain().empty());
}

INSTANTIATE_TEST_SUITE_P(ConstructorOverloads,
                         BatchLogRecordProcessorClampTest,
                         testing::Values(0, 1, 2));
#endif

TEST_F(BatchLogRecordProcessorTest, TestShutdownTimeoutWithBlockedExport)
{
  auto batch_sizes  = std::make_shared<std::vector<std::size_t>>();
  auto received     = std::make_shared<std::atomic<std::size_t>>(0);
  auto is_shutdown  = std::make_shared<std::atomic<bool>>(false);
  auto export_calls = std::make_shared<std::atomic<std::size_t>>(0);

  auto exporter = std::make_unique<BlockingMockLogExporter>(
      batch_sizes, received, is_shutdown, std::chrono::milliseconds(0), export_calls);
  auto *exporter_ptr = exporter.get();
  exporter_ptr->SetBlock(true);

  BatchLogRecordProcessorOptions options;
  options.max_queue_size        = 8;
  options.max_export_batch_size = 1;
  options.schedule_delay_millis = std::chrono::milliseconds(10);

  auto processor = GetProcessor(std::move(exporter), options);
  EmitLogs(processor, 1);

  if (!WaitForExportCalls(export_calls, 1, std::chrono::milliseconds(3000)))
  {
    exporter_ptr->SetBlock(false);
    FAIL() << "Exporter did not enter Export()";
    return;
  }

  // Release the exporter after a controlled delay so the existing
  // unbounded join cannot hang the regression test indefinitely.
  std::thread release_worker([exporter_ptr] {
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    exporter_ptr->SetBlock(false);
  });

  const auto start   = std::chrono::steady_clock::now();
  const bool result  = processor->Shutdown(std::chrono::milliseconds(10));
  const auto elapsed = std::chrono::steady_clock::now() - start;

  const auto repeated_start   = std::chrono::steady_clock::now();
  const bool repeated_result  = processor->Shutdown(std::chrono::milliseconds(10));
  const auto repeated_elapsed = std::chrono::steady_clock::now() - repeated_start;

  release_worker.join();

  EXPECT_TRUE(repeated_result);
  EXPECT_LE(repeated_elapsed, std::chrono::milliseconds(150))
      << "Repeated Shutdown must return without waiting";

  EXPECT_FALSE(result) << "Shutdown must report failure when Export() exceeds the timeout";
  EXPECT_LE(elapsed, std::chrono::milliseconds(150))
      << "Shutdown exceeded its timeout while Export() was blocked";

  // The exporter must not be shut down while Export() is blocked.
  // After the worker is released, processor destruction must finish cleanup.
  EXPECT_FALSE(is_shutdown->load());
  processor.reset();
  EXPECT_TRUE(is_shutdown->load())
      << "Exporter Shutdown() was skipped after a timed-out processor Shutdown()";
}

TEST_F(BatchLogRecordProcessorTest, TestShutdownIndefiniteTimeouts)
{
  const std::chrono::microseconds timeouts[] = {std::chrono::microseconds::zero(),
                                                std::chrono::microseconds(-1),
                                                (std::chrono::microseconds::max)() / 2};

  for (const auto timeout : timeouts)
  {
    SCOPED_TRACE(timeout.count());

    auto batch_sizes  = std::make_shared<std::vector<std::size_t>>();
    auto received     = std::make_shared<std::atomic<std::size_t>>(0);
    auto is_shutdown  = std::make_shared<std::atomic<bool>>(false);
    auto export_calls = std::make_shared<std::atomic<std::size_t>>(0);

    auto exporter = std::make_unique<BlockingMockLogExporter>(
        batch_sizes, received, is_shutdown, std::chrono::milliseconds(0), export_calls);

    auto *exporter_ptr = exporter.get();
    exporter_ptr->SetBlock(true);

    BatchLogRecordProcessorOptions options;
    options.max_queue_size        = 8;
    options.max_export_batch_size = 1;
    options.schedule_delay_millis = std::chrono::milliseconds(10);

    auto processor = GetProcessor(std::move(exporter), options);
    EmitLogs(processor, 1);

    if (!WaitForExportCalls(export_calls, 1, std::chrono::milliseconds(3000)))
    {
      exporter_ptr->SetBlock(false);
      FAIL() << "Exporter did not enter Export()";
      return;
    }

    std::thread release_worker([exporter_ptr] {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      exporter_ptr->SetBlock(false);
    });

    const bool result             = processor->Shutdown(timeout);
    const bool shutdown_at_return = is_shutdown->load();

    release_worker.join();

    EXPECT_TRUE(result);
    EXPECT_TRUE(shutdown_at_return);
    EXPECT_EQ(received->load(), 1U);
    EXPECT_TRUE(processor->Shutdown(timeout));
  }
}

TEST_F(BatchLogRecordProcessorTest, TestShutdown)
{
  // initialize a batch log processor with the test exporter
  std::shared_ptr<std::vector<std::unique_ptr<MockLogRecordable>>> logs_received(
      new std::vector<std::unique_ptr<MockLogRecordable>>);
  std::shared_ptr<std::atomic<std::size_t>> force_flush_counter(new std::atomic<std::size_t>(0));
  std::shared_ptr<std::atomic<bool>> is_shutdown(new std::atomic<bool>(false));
  std::shared_ptr<std::atomic<bool>> is_export_completed(new std::atomic<bool>(false));

  auto exporter =
      new MockLogExporter(logs_received, force_flush_counter, is_shutdown, is_export_completed);
  auto batch_processor = std::shared_ptr<LogRecordProcessor>(
      new BatchLogRecordProcessor(std::unique_ptr<LogRecordExporter>(exporter)));

  // Create a few test log records and send them to the processor
  const int num_logs = 3;

  for (int i = 0; i < num_logs; ++i)
  {
    auto log = batch_processor->MakeRecordable();
    static_cast<MockLogRecordable *>(log.get())->SetBody("Log" + std::to_string(i));
    batch_processor->OnEmit(std::move(log));
  }

  // Test that shutting down the processor will first wait for the
  // current batch of logs to be sent to the log exporter
  // by checking the number of logs sent and the names of the logs sent
  EXPECT_EQ(true, batch_processor->Shutdown());
  // It's safe to shutdown again
  EXPECT_TRUE(batch_processor->Shutdown());

  EXPECT_EQ(num_logs, logs_received->size());

  // Assume logs are received by exporter in same order as sent by processor
  for (int i = 0; i < num_logs; ++i)
  {
    EXPECT_EQ("Log" + std::to_string(i), logs_received->at(i)->GetBody());
  }

  // Also check that the processor is shut down at the end
  EXPECT_TRUE(is_shutdown->load());
  EXPECT_EQ((std::chrono::microseconds::max)(), exporter->GetShutdownTimeout());
}

TEST_F(BatchLogRecordProcessorTest, TestForceFlush)
{
  std::shared_ptr<std::atomic<std::size_t>> force_flush_counter(new std::atomic<std::size_t>(0));
  std::shared_ptr<std::atomic<bool>> is_shutdown(new std::atomic<bool>(false));
  std::shared_ptr<std::vector<std::unique_ptr<MockLogRecordable>>> logs_received(
      new std::vector<std::unique_ptr<MockLogRecordable>>);

  auto batch_processor = GetMockProcessor(logs_received, force_flush_counter, is_shutdown);
  const int num_logs   = 2048;

  for (int i = 0; i < num_logs; ++i)
  {
    auto log = batch_processor->MakeRecordable();
    static_cast<MockLogRecordable *>(log.get())->SetBody("Log" + std::to_string(i));
    batch_processor->OnEmit(std::move(log));
  }

  EXPECT_TRUE(batch_processor->ForceFlush());
  EXPECT_GT(force_flush_counter->load(), 0);

  EXPECT_EQ(num_logs, logs_received->size());
  for (int i = 0; i < num_logs; ++i)
  {
    EXPECT_EQ("Log" + std::to_string(i), logs_received->at(i)->GetBody());
  }

  // Create some more logs to make sure that the processor still works
  for (int i = 0; i < num_logs; ++i)
  {
    auto log = batch_processor->MakeRecordable();
    static_cast<MockLogRecordable *>(log.get())->SetBody("Log" + std::to_string(i));
    batch_processor->OnEmit(std::move(log));
  }

  std::size_t force_flush_counter_before = force_flush_counter->load();
  EXPECT_TRUE(batch_processor->ForceFlush());
  EXPECT_GT(force_flush_counter->load(), force_flush_counter_before);

  EXPECT_EQ(num_logs * 2, logs_received->size());
  for (int i = 0; i < num_logs * 2; ++i)
  {
    EXPECT_EQ("Log" + std::to_string(i % num_logs), logs_received->at(i)->GetBody());
  }
}

TEST_F(BatchLogRecordProcessorTest, TestHalfFullWakeupDoesNotDrainPartialBatch)
{
  std::shared_ptr<std::vector<std::size_t>> batch_sizes(new std::vector<std::size_t>());
  std::shared_ptr<std::atomic<std::size_t>> logs_received_count(new std::atomic<std::size_t>(0));
  std::shared_ptr<std::atomic<bool>> is_shutdown(new std::atomic<bool>(false));
  std::shared_ptr<std::atomic<std::size_t>> export_call_count(new std::atomic<std::size_t>(0));

  auto *exporter_raw = new BlockingMockLogExporter(batch_sizes, logs_received_count, is_shutdown,
                                                   std::chrono::milliseconds(0), export_call_count);

  BatchLogRecordProcessorOptions options;
  options.max_queue_size        = 100;
  options.schedule_delay_millis = std::chrono::milliseconds(5000);
  options.max_export_batch_size = 100;
  auto batch_processor = GetProcessor(std::unique_ptr<LogRecordExporter>(exporter_raw), options);

  exporter_raw->SetBlock(true);
  EmitLogs(batch_processor, 50);
  EXPECT_TRUE(WaitForExportCalls(export_call_count, 1));
  EXPECT_EQ(50u, logs_received_count->load());

  EmitLogs(batch_processor, 10);
  exporter_raw->SetBlock(false);
  std::this_thread::sleep_for(std::chrono::milliseconds(200));

  EXPECT_EQ(1u, export_call_count->load());
  EXPECT_EQ(50u, logs_received_count->load());

  EXPECT_TRUE(batch_processor->ForceFlush());
  EXPECT_EQ(60u, logs_received_count->load());

  auto sizes = exporter_raw->GetBatchSizes();
  ASSERT_EQ(2u, sizes.size());
  EXPECT_EQ(50u, sizes[0]);
  EXPECT_EQ(10u, sizes[1]);

  EXPECT_TRUE(batch_processor->Shutdown());
}

TEST_F(BatchLogRecordProcessorTest, TestWaitsForFullBatch)
{
  std::shared_ptr<std::vector<std::size_t>> batch_sizes(new std::vector<std::size_t>());
  std::shared_ptr<std::atomic<std::size_t>> logs_received_count(new std::atomic<std::size_t>(0));
  std::shared_ptr<std::atomic<bool>> is_shutdown(new std::atomic<bool>(false));
  std::shared_ptr<std::atomic<std::size_t>> export_call_count(new std::atomic<std::size_t>(0));

  auto *exporter_raw = new BlockingMockLogExporter(batch_sizes, logs_received_count, is_shutdown,
                                                   std::chrono::milliseconds(0), export_call_count);

  BatchLogRecordProcessorOptions options;
  options.max_queue_size        = 1000;
  options.schedule_delay_millis = std::chrono::milliseconds(5000);
  options.max_export_batch_size = 100;
  auto batch_processor = GetProcessor(std::unique_ptr<LogRecordExporter>(exporter_raw), options);

  exporter_raw->SetBlock(true);
  EmitLogs(batch_processor, 100);
  EXPECT_TRUE(WaitForExportCalls(export_call_count, 1));

  EmitLogs(batch_processor, 99);
  exporter_raw->SetBlock(false);
  std::this_thread::sleep_for(std::chrono::milliseconds(200));

  EXPECT_EQ(1u, export_call_count->load());
  EXPECT_EQ(100u, logs_received_count->load());

  EmitLogs(batch_processor, 1);
  EXPECT_TRUE(WaitForExportCalls(export_call_count, 2, std::chrono::milliseconds(2000)));
  EXPECT_EQ(200u, logs_received_count->load());

  auto sizes = exporter_raw->GetBatchSizes();
  ASSERT_EQ(2u, sizes.size());
  EXPECT_EQ(100u, sizes[0]);
  EXPECT_EQ(100u, sizes[1]);

  EXPECT_TRUE(batch_processor->Shutdown());
}

TEST_F(BatchLogRecordProcessorTest, TestShutdownRespectsMaxExportBatchSize)
{
  std::shared_ptr<std::vector<std::size_t>> batch_sizes(new std::vector<std::size_t>());
  std::shared_ptr<std::atomic<std::size_t>> logs_received_count(new std::atomic<std::size_t>(0));
  std::shared_ptr<std::atomic<bool>> is_shutdown(new std::atomic<bool>(false));

  auto *exporter_raw = new BlockingMockLogExporter(batch_sizes, logs_received_count, is_shutdown);

  BatchLogRecordProcessorOptions options;
  options.max_queue_size        = 1000;
  options.schedule_delay_millis = std::chrono::milliseconds(5000);
  options.max_export_batch_size = 100;
  auto batch_processor = GetProcessor(std::unique_ptr<LogRecordExporter>(exporter_raw), options);

  const int num_logs = 250;
  EmitLogs(batch_processor, num_logs);

  EXPECT_TRUE(batch_processor->Shutdown());

  EXPECT_EQ(static_cast<std::size_t>(num_logs), logs_received_count->load());
  for (std::size_t size : exporter_raw->GetBatchSizes())
  {
    EXPECT_GT(size, 0u);
    EXPECT_LE(size, 100u);
  }
}

TEST_F(BatchLogRecordProcessorTest, TestForceFlushExportsAllBufferedLogs)
{
  std::shared_ptr<std::vector<std::size_t>> batch_sizes(new std::vector<std::size_t>());
  std::shared_ptr<std::atomic<std::size_t>> logs_received_count(new std::atomic<std::size_t>(0));
  std::shared_ptr<std::atomic<bool>> is_shutdown(new std::atomic<bool>(false));
  std::shared_ptr<std::atomic<std::size_t>> export_call_count(new std::atomic<std::size_t>(0));

  auto *exporter_raw =
      new BlockingMockLogExporter(batch_sizes, logs_received_count, is_shutdown,
                                  std::chrono::milliseconds(100), export_call_count);

  BatchLogRecordProcessorOptions options;
  options.max_queue_size        = 1000;
  options.schedule_delay_millis = std::chrono::milliseconds(5000);
  options.max_export_batch_size = 100;
  auto batch_processor = GetProcessor(std::unique_ptr<LogRecordExporter>(exporter_raw), options);

  const int num_logs = 250;
  EmitLogs(batch_processor, num_logs);

  EXPECT_TRUE(batch_processor->ForceFlush());

  EXPECT_EQ(static_cast<std::size_t>(num_logs), logs_received_count->load());
  for (std::size_t size : exporter_raw->GetBatchSizes())
  {
    EXPECT_GT(size, 0u);
    EXPECT_LE(size, 100u);
  }

  EXPECT_TRUE(batch_processor->Shutdown());
}

TEST_F(BatchLogRecordProcessorTest, TestForceFlushDoesNotPermanentlyDrain)
{
  std::shared_ptr<std::vector<std::size_t>> batch_sizes(new std::vector<std::size_t>());
  std::shared_ptr<std::atomic<std::size_t>> logs_received_count(new std::atomic<std::size_t>(0));
  std::shared_ptr<std::atomic<bool>> is_shutdown(new std::atomic<bool>(false));
  std::shared_ptr<std::atomic<std::size_t>> export_call_count(new std::atomic<std::size_t>(0));

  auto *exporter_raw = new BlockingMockLogExporter(batch_sizes, logs_received_count, is_shutdown,
                                                   std::chrono::milliseconds(0), export_call_count);

  BatchLogRecordProcessorOptions options;
  options.max_queue_size        = 1000;
  options.schedule_delay_millis = std::chrono::milliseconds(2000);
  options.max_export_batch_size = 100;
  auto batch_processor = GetProcessor(std::unique_ptr<LogRecordExporter>(exporter_raw), options);

  EmitLogs(batch_processor, 50);
  EXPECT_TRUE(batch_processor->ForceFlush());
  EXPECT_EQ(50u, logs_received_count->load());

  exporter_raw->SetBlock(true);
  EmitLogs(batch_processor, 100);
  EXPECT_TRUE(WaitForExportCalls(export_call_count, 2));
  {
    auto sizes = exporter_raw->GetBatchSizes();
    EXPECT_GE(sizes.size(), 2u);
    if (sizes.size() > 1)
    {
      EXPECT_EQ(100u, sizes[1]);
    }
  }

  EmitLogs(batch_processor, 5);
  exporter_raw->SetBlock(false);
  std::this_thread::sleep_for(std::chrono::milliseconds(200));

  EXPECT_EQ(150u, logs_received_count->load());
  EXPECT_EQ(2u, exporter_raw->GetBatchSizes().size());

  EXPECT_TRUE(batch_processor->ForceFlush());
  EXPECT_EQ(155u, logs_received_count->load());

  for (std::size_t size : exporter_raw->GetBatchSizes())
  {
    EXPECT_LE(size, 100u);
  }

  EXPECT_TRUE(batch_processor->Shutdown());
}

TEST_F(BatchLogRecordProcessorTest, TestManyLogsLoss)
{
  /* Test that when exporting more than max_queue_size logs, some are most likely lost*/

  std::shared_ptr<std::atomic<std::size_t>> force_flush_counter(new std::atomic<std::size_t>(0));
  std::shared_ptr<std::atomic<bool>> is_shutdown(new std::atomic<bool>(false));
  std::shared_ptr<std::vector<std::unique_ptr<MockLogRecordable>>> logs_received(
      new std::vector<std::unique_ptr<MockLogRecordable>>);

  const int max_queue_size = 4096;

  auto batch_processor = GetMockProcessor(logs_received, force_flush_counter, is_shutdown);

  // Create max_queue_size log records
  for (int i = 0; i < max_queue_size; ++i)
  {
    auto log = batch_processor->MakeRecordable();
    static_cast<MockLogRecordable *>(log.get())->SetBody("Log" + std::to_string(i));
    batch_processor->OnEmit(std::move(log));
  }

  EXPECT_TRUE(batch_processor->ForceFlush());

  // Log should be exported by now
  EXPECT_GE(max_queue_size, logs_received->size());
}

TEST_F(BatchLogRecordProcessorTest, TestManyLogsLossLess)
{
  /* Test that no logs are lost when sending max_queue_size logs */

  std::shared_ptr<std::atomic<std::size_t>> force_flush_counter(new std::atomic<std::size_t>(0));
  std::shared_ptr<std::atomic<bool>> is_shutdown(new std::atomic<bool>(false));
  std::shared_ptr<std::vector<std::unique_ptr<MockLogRecordable>>> logs_received(
      new std::vector<std::unique_ptr<MockLogRecordable>>);
  auto batch_processor = GetMockProcessor(logs_received, force_flush_counter, is_shutdown);

  const int num_logs = 2048;

  for (int i = 0; i < num_logs; ++i)
  {
    auto log = batch_processor->MakeRecordable();
    static_cast<MockLogRecordable *>(log.get())->SetBody("Log" + std::to_string(i));
    batch_processor->OnEmit(std::move(log));
  }

  EXPECT_TRUE(batch_processor->ForceFlush());

  EXPECT_EQ(num_logs, logs_received->size());
  for (int i = 0; i < num_logs; ++i)
  {
    EXPECT_EQ("Log" + std::to_string(i), logs_received->at(i)->GetBody());
  }
}

TEST_F(BatchLogRecordProcessorTest, TestScheduledDelayMillis)
{
  /* Test that max_export_batch_size logs are exported every scheduled_delay_millis
     seconds */

  std::shared_ptr<std::atomic<std::size_t>> force_flush_counter(new std::atomic<std::size_t>(0));
  std::shared_ptr<std::atomic<bool>> is_shutdown(new std::atomic<bool>(false));
  std::shared_ptr<std::atomic<bool>> is_export_completed(new std::atomic<bool>(false));
  std::shared_ptr<std::vector<std::unique_ptr<MockLogRecordable>>> logs_received(
      new std::vector<std::unique_ptr<MockLogRecordable>>);

  const std::chrono::milliseconds export_delay(0);
  const std::chrono::milliseconds scheduled_delay_millis(2000);
  const size_t max_export_batch_size = 512;

  auto batch_processor =
      GetMockProcessor(logs_received, force_flush_counter, is_shutdown, is_export_completed,
                       export_delay, scheduled_delay_millis);

  for (std::size_t i = 0; i < max_export_batch_size; ++i)
  {
    auto log = batch_processor->MakeRecordable();
    static_cast<MockLogRecordable *>(log.get())->SetBody("Log" + std::to_string(i));
    batch_processor->OnEmit(std::move(log));
  }
  // Sleep for scheduled_delay_millis milliseconds
  std::this_thread::sleep_for(scheduled_delay_millis);

  // small delay to give time to export, which is being performed
  // asynchronously by the worker thread (this thread will not
  // forcibly join() the main thread unless processor's shutdown() is called).
  std::this_thread::sleep_for(std::chrono::milliseconds(200));

  // Logs should be exported by now
  EXPECT_TRUE(is_export_completed->load());
  EXPECT_EQ(max_export_batch_size, logs_received->size());
  for (size_t i = 0; i < max_export_batch_size; ++i)
  {
    EXPECT_EQ("Log" + std::to_string(i), logs_received->at(i)->GetBody());
  }
}

TEST_F(BatchLogRecordProcessorTest, TestDefaultValues)
{
  BatchLogRecordProcessorOptions options;

  EXPECT_EQ(options.max_queue_size, static_cast<size_t>(2048));
  EXPECT_EQ(options.schedule_delay_millis, std::chrono::milliseconds(1000));
  EXPECT_EQ(options.export_timeout_millis, std::chrono::milliseconds(30000));
  EXPECT_EQ(options.max_export_batch_size, static_cast<size_t>(512));
}

TEST_F(BatchLogRecordProcessorTest, TestMaxQueueSizeFromEnv)
{
  setenv("OTEL_BLRP_MAX_QUEUE_SIZE", "1234", 1);

  BatchLogRecordProcessorOptions options;

  EXPECT_EQ(options.max_queue_size, static_cast<size_t>(1234));

  unsetenv("OTEL_BLRP_MAX_QUEUE_SIZE");
}

TEST_F(BatchLogRecordProcessorTest, TestScheduleDelayFromEnv)
{
  setenv("OTEL_BLRP_SCHEDULE_DELAY", "7s", 1);

  BatchLogRecordProcessorOptions options;

  EXPECT_EQ(options.schedule_delay_millis, std::chrono::milliseconds(7000));

  unsetenv("OTEL_BLRP_SCHEDULE_DELAY");
}

TEST_F(BatchLogRecordProcessorTest, TestScheduleDelayInvalidValueFromEnv)
{
  setenv("OTEL_BLRP_SCHEDULE_DELAY", "invalid_value", 1);

  BatchLogRecordProcessorOptions options;

  EXPECT_EQ(options.schedule_delay_millis, std::chrono::milliseconds(1000));

  unsetenv("OTEL_BLRP_SCHEDULE_DELAY");
}

TEST_F(BatchLogRecordProcessorTest, TestScheduleDelayInvalidEdgeCasesFromEnv)
{
  struct TestCase
  {
    const char *value;
    const char *description;
  };

  const std::vector<TestCase> cases = {
      {"-5ms", "negative duration"},
      {"0ms", "zero duration"},
      {"999999999999999999999s", "overflow"},
      {"", "empty string"},
  };

  for (const auto &tc : cases)
  {
    setenv("OTEL_BLRP_SCHEDULE_DELAY", tc.value, 1);

    BatchLogRecordProcessorOptions options;

    EXPECT_EQ(options.schedule_delay_millis, std::chrono::milliseconds(1000))
        << "Failed for case: " << tc.description << " (value='" << tc.value << "')";

    unsetenv("OTEL_BLRP_SCHEDULE_DELAY");
  }
}

TEST_F(BatchLogRecordProcessorTest, TestExportTimeoutFromEnv)
{
  setenv("OTEL_BLRP_EXPORT_TIMEOUT", "250ms", 1);

  BatchLogRecordProcessorOptions options;

  EXPECT_EQ(options.export_timeout_millis, std::chrono::milliseconds(250));

  unsetenv("OTEL_BLRP_EXPORT_TIMEOUT");
}

TEST_F(BatchLogRecordProcessorTest, TestMaxExportBatchSizeFromEnv)
{
  setenv("OTEL_BLRP_MAX_EXPORT_BATCH_SIZE", "42", 1);

  BatchLogRecordProcessorOptions options;

  EXPECT_EQ(options.max_export_batch_size, static_cast<size_t>(42));

  unsetenv("OTEL_BLRP_MAX_EXPORT_BATCH_SIZE");
}

TEST_F(BatchLogRecordProcessorTest, TestOptionsReadFromMultipleEnvVars)
{
  setenv("OTEL_BLRP_MAX_QUEUE_SIZE", "3000", 1);
  setenv("OTEL_BLRP_SCHEDULE_DELAY", "2s", 1);
  setenv("OTEL_BLRP_EXPORT_TIMEOUT", "1s", 1);
  setenv("OTEL_BLRP_MAX_EXPORT_BATCH_SIZE", "256", 1);

  BatchLogRecordProcessorOptions options;

  EXPECT_EQ(options.max_queue_size, static_cast<size_t>(3000));
  EXPECT_EQ(options.schedule_delay_millis, std::chrono::milliseconds(2000));
  EXPECT_EQ(options.export_timeout_millis, std::chrono::milliseconds(1000));
  EXPECT_EQ(options.max_export_batch_size, static_cast<size_t>(256));

  unsetenv("OTEL_BLRP_MAX_QUEUE_SIZE");
  unsetenv("OTEL_BLRP_SCHEDULE_DELAY");
  unsetenv("OTEL_BLRP_EXPORT_TIMEOUT");
  unsetenv("OTEL_BLRP_MAX_EXPORT_BATCH_SIZE");
}

}  // namespace
