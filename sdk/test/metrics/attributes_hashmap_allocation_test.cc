// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>
#include <cstddef>  // IWYU pragma: keep
#include <cstdlib>
#include <memory>
#include <new>
#include <string>
#include <utility>

#include "opentelemetry/common/macros.h"
#include "opentelemetry/nostd/function_ref.h"
#include "opentelemetry/sdk/metrics/aggregation/aggregation.h"
#include "opentelemetry/sdk/metrics/aggregation/drop_aggregation.h"
#include "opentelemetry/sdk/metrics/instruments.h"
#include "opentelemetry/sdk/metrics/state/attributes_hashmap.h"

#if OPENTELEMETRY_HAVE_EXCEPTIONS
namespace
{
thread_local std::size_t live_allocation_count = 0;
}  // namespace

// Keep allocation counting in this dedicated test executable, so that no other test creates the
// overflow attributes first.
// Keep the malloc/free implementations out of line to avoid GCC mismatch warnings.
#  if defined(__GNUC__) && !defined(__clang__)
[[gnu::noinline]]
#  endif
void *operator new(std::size_t size)
{
  if (void *result = std::malloc(size == 0 ? 1 : size))  // NOLINT(cppcoreguidelines-no-malloc)
  {
    ++live_allocation_count;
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
  if (ptr != nullptr)
  {
    --live_allocation_count;
  }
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

using opentelemetry::sdk::metrics::Aggregation;
using opentelemetry::sdk::metrics::AttributesHashMap;
using opentelemetry::sdk::metrics::DropAggregation;
using opentelemetry::sdk::metrics::kAttributesLimitOverflowKey;
using opentelemetry::sdk::metrics::kAttributesLimitOverflowValue;
using opentelemetry::sdk::metrics::MetricAttributes;

TEST(AttributesHashMapAllocation, RecordingAllocatesNothingThatOutlivesTheHashMap)
{
  auto create_aggregation = []() -> std::unique_ptr<Aggregation> {
    return std::make_unique<DropAggregation>();
  };

  const std::size_t before = live_allocation_count;
  {
    AttributesHashMap hash_map;
    hash_map.GetOrSetDefault(MetricAttributes{{"k1", "v1"}}, create_aggregation);
    EXPECT_EQ(hash_map.Size(), 1U);
  }

  EXPECT_EQ(before, live_allocation_count);
}

TEST(AttributesHashMapAllocation, OverflowAllocatesNothingThatOutlivesTheHashMap)
{
  auto create_aggregation = []() -> std::unique_ptr<Aggregation> {
    return std::make_unique<DropAggregation>();
  };

  const std::size_t before = live_allocation_count;
  {
    AttributesHashMap hash_map(1);
    hash_map.GetOrSetDefault(MetricAttributes{{"k1", "v1"}}, create_aggregation);
    // The limit is reached, so these attributes go to the overflow entry.
    hash_map.GetOrSetDefault(MetricAttributes{{"k1", "v2"}}, create_aggregation);
    EXPECT_EQ(hash_map.Size(), 2U);
    EXPECT_TRUE(hash_map.Has(
        MetricAttributes{{kAttributesLimitOverflowKey, kAttributesLimitOverflowValue}}));
  }

  EXPECT_EQ(before, live_allocation_count);
}
#endif
