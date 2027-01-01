// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <chrono>

#include "opentelemetry/version.h"

OPENTELEMETRY_BEGIN_NAMESPACE
namespace sdk
{
namespace common
{

// Shared timeout budget across sequential blocking calls.
// Zero (indefinite) and max() (unlimited) are preserved as-is.
// Finite timeouts clamp to 1us once elapsed time exhausts the budget.
class TimeoutBudget
{
public:
  explicit TimeoutBudget(std::chrono::microseconds timeout) noexcept
      : timeout_(timeout),
        is_indefinite_(timeout == std::chrono::microseconds::zero()),
        is_unlimited_(timeout == (std::chrono::microseconds::max)()),
        start_(std::chrono::steady_clock::now())
  {}

  std::chrono::microseconds Remaining() const noexcept
  {
    if (is_indefinite_ || is_unlimited_)
    {
      return timeout_;
    }
    if (timeout_ < std::chrono::microseconds::zero())
    {
      return std::chrono::microseconds(1);
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - start_);
    if (elapsed <= std::chrono::microseconds::zero())
    {
      return timeout_;
    }
    if (elapsed >= timeout_)
    {
      return std::chrono::microseconds(1);
    }
    return timeout_ - elapsed;
  }

private:
  const std::chrono::microseconds timeout_;
  const bool is_indefinite_;
  const bool is_unlimited_;
  const std::chrono::steady_clock::time_point start_;
};

}  // namespace common
}  // namespace sdk
OPENTELEMETRY_END_NAMESPACE
