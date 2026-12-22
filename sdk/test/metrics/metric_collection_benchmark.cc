// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include <benchmark/benchmark.h>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "opentelemetry/context/context.h"
#include "opentelemetry/metrics/meter.h"
#include "opentelemetry/metrics/sync_instruments.h"
#include "opentelemetry/nostd/shared_ptr.h"
#include "opentelemetry/nostd/unique_ptr.h"
#include "opentelemetry/sdk/metrics/export/metric_producer.h"
#include "opentelemetry/sdk/metrics/instruments.h"
#include "opentelemetry/sdk/metrics/meter_provider.h"
#include "opentelemetry/sdk/metrics/metric_reader.h"

using namespace opentelemetry::sdk::metrics;

namespace
{

class BenchmarkReader : public MetricReader
{
public:
  explicit BenchmarkReader(AggregationTemporality temporality) : temporality_(temporality) {}

  AggregationTemporality GetAggregationTemporality(
      InstrumentType /* instrument_type */) const noexcept override
  {
    return temporality_;
  }

private:
  bool OnForceFlush(std::chrono::microseconds /* timeout */) noexcept override { return true; }
  bool OnShutDown(std::chrono::microseconds /* timeout */) noexcept override { return true; }

  AggregationTemporality temporality_;
};

std::vector<std::map<std::string, std::string>> MakeAttributeSets(int64_t series_count)
{
  std::vector<std::map<std::string, std::string>> attribute_sets;
  for (int64_t i = 0; i < series_count; ++i)
  {
    attribute_sets.push_back({{"http.request.method", "GET"},
                              {"http.route", "/api/v1/resource/" + std::to_string(i)},
                              {"http.response.status_code", "200"}});
  }
  return attribute_sets;
}

template <class RecordAll>
void CollectLoop(benchmark::State &state, MetricReader &reader, RecordAll record_all)
{
  for (auto _ : state)
  {
    state.PauseTiming();
    record_all();
    state.ResumeTiming();

    reader.Collect([](ResourceMetrics &resource_metrics) {
      benchmark::DoNotOptimize(resource_metrics);
      return true;
    });
  }
  state.SetItemsProcessed(state.iterations() * state.range(0));
}

void BM_Collect_Counter(benchmark::State &state, AggregationTemporality temporality)
{
  MeterProvider provider;
  auto reader = std::make_shared<BenchmarkReader>(temporality);
  provider.AddMetricReader(reader);
  auto counter = provider.GetMeter("benchmark_meter")->CreateUInt64Counter("benchmark_counter");
  const auto attribute_sets = MakeAttributeSets(state.range(0));

  CollectLoop(state, *reader, [&] {
    for (const auto &attributes : attribute_sets)
    {
      counter->Add(1, attributes);
    }
  });
}
BENCHMARK_CAPTURE(BM_Collect_Counter, Delta, AggregationTemporality::kDelta)
    ->ArgName("series")
    ->Arg(10)
    ->Arg(1000)
    ->Unit(benchmark::kMicrosecond);
BENCHMARK_CAPTURE(BM_Collect_Counter, Cumulative, AggregationTemporality::kCumulative)
    ->ArgName("series")
    ->Arg(10)
    ->Arg(1000)
    ->Unit(benchmark::kMicrosecond);

void BM_Collect_Histogram(benchmark::State &state, AggregationTemporality temporality)
{
  MeterProvider provider;
  auto reader = std::make_shared<BenchmarkReader>(temporality);
  provider.AddMetricReader(reader);
  auto histogram =
      provider.GetMeter("benchmark_meter")->CreateDoubleHistogram("benchmark_histogram");
  const auto attribute_sets = MakeAttributeSets(state.range(0));
  const opentelemetry::context::Context context{};

  CollectLoop(state, *reader, [&] {
    for (const auto &attributes : attribute_sets)
    {
      histogram->Record(12.5, attributes, context);
    }
  });
}
BENCHMARK_CAPTURE(BM_Collect_Histogram, Delta, AggregationTemporality::kDelta)
    ->ArgName("series")
    ->Arg(10)
    ->Arg(1000)
    ->Unit(benchmark::kMicrosecond);
BENCHMARK_CAPTURE(BM_Collect_Histogram, Cumulative, AggregationTemporality::kCumulative)
    ->ArgName("series")
    ->Arg(10)
    ->Arg(1000)
    ->Unit(benchmark::kMicrosecond);

void BM_Collect_ManyInstruments(benchmark::State &state, AggregationTemporality temporality)
{
  MeterProvider provider;
  auto reader = std::make_shared<BenchmarkReader>(temporality);
  provider.AddMetricReader(reader);
  auto meter = provider.GetMeter("benchmark_meter");
  std::vector<opentelemetry::nostd::unique_ptr<opentelemetry::metrics::Counter<uint64_t>>> counters;
  for (int64_t i = 0; i < state.range(0); ++i)
  {
    counters.push_back(meter->CreateUInt64Counter("benchmark_counter_" + std::to_string(i)));
  }

  CollectLoop(state, *reader, [&] {
    for (auto &counter : counters)
    {
      counter->Add(1);
    }
  });
}
BENCHMARK_CAPTURE(BM_Collect_ManyInstruments, Delta, AggregationTemporality::kDelta)
    ->ArgName("instruments")
    ->Arg(10)
    ->Arg(100)
    ->Arg(1000)
    ->Unit(benchmark::kMicrosecond);
BENCHMARK_CAPTURE(BM_Collect_ManyInstruments, Cumulative, AggregationTemporality::kCumulative)
    ->ArgName("instruments")
    ->Arg(10)
    ->Arg(100)
    ->Arg(1000)
    ->Unit(benchmark::kMicrosecond);

}  // namespace

BENCHMARK_MAIN();
