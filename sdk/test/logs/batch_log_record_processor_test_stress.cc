// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <utility>

#include "opentelemetry/nostd/span.h"
#include "opentelemetry/sdk/common/exporter_utils.h"
#include "opentelemetry/sdk/logs/batch_log_record_processor.h"
#include "opentelemetry/sdk/logs/batch_log_record_processor_options.h"
#include "opentelemetry/sdk/logs/exporter.h"
#include "opentelemetry/sdk/logs/read_write_log_record.h"
#include "opentelemetry/sdk/logs/recordable.h"
#include "opentelemetry/version.h"

OPENTELEMETRY_BEGIN_NAMESPACE

namespace
{

class CountingLogRecordExporter final : public sdk::logs::LogRecordExporter
{
public:
  explicit CountingLogRecordExporter(
      std::shared_ptr<std::atomic<std::size_t>> exported_count) noexcept
      : exported_count_(std::move(exported_count))
  {}

  std::unique_ptr<sdk::logs::Recordable> MakeRecordable() noexcept override
  {
    return std::unique_ptr<sdk::logs::Recordable>(new sdk::logs::ReadWriteLogRecord);
  }

  sdk::common::ExportResult Export(
      const nostd::span<std::unique_ptr<sdk::logs::Recordable>> &records) noexcept override
  {
    exported_count_->fetch_add(records.size(), std::memory_order_relaxed);
    return sdk::common::ExportResult::kSuccess;
  }

  bool ForceFlush(std::chrono::microseconds /*timeout*/) noexcept override { return true; }

  bool Shutdown(std::chrono::microseconds /*timeout*/) noexcept override { return true; }

private:
  std::shared_ptr<std::atomic<std::size_t>> exported_count_;
};

// A lost wakeup results in the worker being parked for the entire schedule delay,
// so the watchdog only has to separate "instant" from "parked for the entire delay"
// while being generous enough to avoid false positives on slow CI runners.
constexpr std::chrono::minutes kParkScheduleDelay{10};
constexpr std::chrono::minutes kWakeupWatchdog{1};

// Runs `operation` on another thread and aborts the binary if it does not return in time.
template <typename Operation>
bool CallWithWatchdog(const char *operation_name,
                      const char *stall_hint,
                      int round,
                      const Operation &operation)
{
  auto result = std::async(std::launch::async, operation);
  if (result.wait_for(kWakeupWatchdog) == std::future_status::timeout)
  {
    std::cerr << operation_name << " did not return within " << kWakeupWatchdog.count()
              << "m at round " << round << ". " << stall_hint << '\n';
    std::abort();
  }
  return result.get();
}

// Busy-spins a scheduling-independent amount to offset the next call within a race window.
void BusySpin(int iterations)
{
  volatile int spin_sink = 0;
  for (int s = 0; s < iterations; ++s)
  {
    int next  = spin_sink;
    spin_sink = next + 1;
  }
}

template <typename Operation>
void RunWorkerParkRace(const char *operation_name, const char *stall_hint, Operation operation)
{
  constexpr int kRounds    = 2000;
  constexpr int kSpinSweep = 50;

  for (int round = 0; round < kRounds; ++round)
  {
    auto exported_count = std::make_shared<std::atomic<std::size_t>>(0);

    sdk::logs::BatchLogRecordProcessorOptions options;
    options.schedule_delay_millis = kParkScheduleDelay;
    options.max_queue_size        = 4096;
    options.max_export_batch_size = 512;

    auto processor = std::make_shared<sdk::logs::BatchLogRecordProcessor>(
        std::make_unique<CountingLogRecordExporter>(exported_count), options);

    // Vary the offset across a sweep so that over the whole set we have a better chance of hitting
    // the race window.
    BusySpin(round * kSpinSweep);
    processor->OnEmit(processor->MakeRecordable());

    EXPECT_TRUE(CallWithWatchdog(operation_name, stall_hint, round,
                                 [operation, processor] { return operation(*processor); }));
    EXPECT_EQ(exported_count->load(std::memory_order_relaxed), 1u);

    // Shutdown() already joined the worker; ForceFlush() left it running. Join it either way
    // before the next round.
    EXPECT_TRUE(CallWithWatchdog("teardown Shutdown()",
                                 "possible lost shutdown wakeup stall during worker join()", round,
                                 [processor] { return processor->Shutdown(); }));
  }
}

// Catch a lost cv wakeup during Shutdown(). A lost wakeup parks the worker for the whole schedule
// delay, so the untimed join() inside Shutdown() blocks for that long.
TEST(BatchLogRecordProcessorStress, ShutdownRacesWorkerPark)
{
  RunWorkerParkRace(
      "ShutdownRacesWorkerPark: Shutdown()",
      "possible lost shutdown wakeup stall during worker join()",
      [](sdk::logs::BatchLogRecordProcessor &processor) { return processor.Shutdown(); });
}

// Catch a lost cv wakeup during ForceFlush(). A lost wakeup parks the worker for the whole
// schedule delay before it services the flush, so ForceFlush() blocks for that long.
TEST(BatchLogRecordProcessorStress, ForceFlushRacesWorkerPark)
{
  RunWorkerParkRace(
      "ForceFlushRacesWorkerPark: ForceFlush()", "possible lost force-flush wakeup",
      [](sdk::logs::BatchLogRecordProcessor &processor) { return processor.ForceFlush(); });
}

// Catch a lost cv wakeup in OnEmit() from the record that fills the queue.
TEST(BatchLogRecordProcessorStress, OnEmitRacesWorkerPark)
{
  constexpr int kRounds              = 200;
  static constexpr int kSweepOffsets = 200;

  auto exported_count = std::make_shared<std::atomic<std::size_t>>(0);

  sdk::logs::BatchLogRecordProcessorOptions options;
  options.schedule_delay_millis = kParkScheduleDelay;
  options.max_queue_size        = 1;
  options.max_export_batch_size = 1;
  sdk::logs::BatchLogRecordProcessor processor(
      std::make_unique<CountingLogRecordExporter>(exported_count), options);

  for (int round = 0; round < kRounds; ++round)
  {
    CallWithWatchdog("OnEmitRacesWorkerPark: export", "possible lost OnEmit wakeup", round,
                     [&processor, &exported_count] {
                       // The worker parks shortly after each export, so sweep short offsets.
                       for (int offset = 0; offset < kSweepOffsets; ++offset)
                       {
                         const std::size_t before = exported_count->load(std::memory_order_relaxed);
                         BusySpin(offset);
                         processor.OnEmit(processor.MakeRecordable());
                         while (exported_count->load(std::memory_order_relaxed) == before)
                         {
                           std::this_thread::yield();
                         }
                       }
                       return true;
                     });
  }
}

}  // namespace

OPENTELEMETRY_END_NAMESPACE
