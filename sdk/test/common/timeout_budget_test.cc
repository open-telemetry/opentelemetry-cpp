// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>
#include <chrono>
#include <string>
#include <thread>

#include "opentelemetry/sdk/common/timeout_budget.h"

using opentelemetry::sdk::common::TimeoutBudget;

TEST(TimeoutBudgetTest, ZeroTimeoutRemainsIndefinite)
{
  TimeoutBudget budget(std::chrono::microseconds::zero());
  std::this_thread::sleep_for(std::chrono::milliseconds(2));
  EXPECT_EQ(std::chrono::microseconds::zero(), budget.Remaining());
}

TEST(TimeoutBudgetTest, MaxTimeoutRemainsUnlimited)
{
  TimeoutBudget budget(std::chrono::microseconds::max());
  std::this_thread::sleep_for(std::chrono::milliseconds(2));
  EXPECT_EQ(std::chrono::microseconds::max(), budget.Remaining());
}

TEST(TimeoutBudgetTest, NegativeTimeoutClampsToOneMicrosecond)
{
  TimeoutBudget neg_one(std::chrono::microseconds(-1));
  EXPECT_EQ(std::chrono::microseconds(1), neg_one.Remaining());

  TimeoutBudget neg_large(std::chrono::microseconds(-5000));
  EXPECT_EQ(std::chrono::microseconds(1), neg_large.Remaining());
}

TEST(TimeoutBudgetTest, PositiveBudgetDecrementsAndClampsToOneMicrosecondOnExhaustion)
{
  const auto initial = std::chrono::milliseconds(50);
  TimeoutBudget budget(initial);

  const auto immediate = budget.Remaining();
  EXPECT_GE(immediate, std::chrono::microseconds(1));
  EXPECT_LE(immediate, std::chrono::duration_cast<std::chrono::microseconds>(initial));

  std::this_thread::sleep_for(std::chrono::milliseconds(60));
  EXPECT_EQ(std::chrono::microseconds(1), budget.Remaining());
}
