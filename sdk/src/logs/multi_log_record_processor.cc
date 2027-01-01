// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include <chrono>
#include <memory>
#include <utility>
#include <vector>

#include "opentelemetry/nostd/string_view.h"
#include "opentelemetry/sdk/common/timeout_budget.h"
#include "opentelemetry/sdk/logs/multi_log_record_processor.h"
#include "opentelemetry/sdk/logs/multi_recordable.h"
#include "opentelemetry/sdk/logs/processor.h"
#include "opentelemetry/sdk/logs/recordable.h"
#include "opentelemetry/version.h"

OPENTELEMETRY_BEGIN_NAMESPACE
namespace sdk
{
namespace logs
{

MultiLogRecordProcessor::MultiLogRecordProcessor(
    std::vector<std::unique_ptr<LogRecordProcessor>> &&processors)
{
  auto log_record_processors = std::move(processors);
  for (auto &processor : log_record_processors)
  {
    AddProcessor(std::move(processor));
  }
}

MultiLogRecordProcessor::~MultiLogRecordProcessor()
{
  InternalForceFlush();
  InternalShutdown();
}

void MultiLogRecordProcessor::AddProcessor(std::unique_ptr<LogRecordProcessor> &&processor)
{
  // Add preocessor to end of the list.
  if (processor)
  {
    processors_.emplace_back(std::move(processor));
  }
}

std::unique_ptr<Recordable> MultiLogRecordProcessor::MakeRecordable() noexcept
{
  auto recordable       = std::unique_ptr<Recordable>(new MultiRecordable());
  auto multi_recordable = static_cast<MultiRecordable *>(recordable.get());
  for (auto &processor : processors_)
  {
    multi_recordable->AddRecordable(*processor, processor->MakeRecordable());
  }
  return recordable;
}

void MultiLogRecordProcessor::OnEmit(std::unique_ptr<Recordable> &&record) noexcept
{
  auto log_record = std::move(record);
  if (!log_record)
  {
    return;
  }
  auto multi_recordable = static_cast<MultiRecordable *>(log_record.get());

  for (auto &processor : processors_)
  {
    auto recordable = multi_recordable->ReleaseRecordable(*processor);
    if (recordable)
    {
      processor->OnEmit(std::move(recordable));
    }
  }
}

bool MultiLogRecordProcessor::EnabledImplementation(
    const opentelemetry::nostd::variant<opentelemetry::trace::SpanContext,
                                        opentelemetry::context::Context> &context_or_span,
    const opentelemetry::sdk::instrumentationscope::InstrumentationScope &instrumentation_scope,
    opentelemetry::logs::Severity severity,
    opentelemetry::nostd::string_view event_name) const noexcept
{
  if (processors_.empty())
  {
    return false;
  }

  for (const auto &processor : processors_)
  {
    if (processor != nullptr &&
        processor->Enabled(context_or_span, instrumentation_scope, severity, event_name))
    {
      return true;
    }
  }

  return false;
}

bool MultiLogRecordProcessor::HasEnabledFilter() const noexcept
{
  for (const auto &processor : processors_)
  {
    if (processor != nullptr && processor->HasEnabledFilter())
    {
      return true;
    }
  }
  return false;
}

bool MultiLogRecordProcessor::RecordableEnforcesLogRecordLimits() const noexcept
{
  for (const auto &processor : processors_)
  {
    if (processor != nullptr && processor->RecordableEnforcesLogRecordLimits())
    {
      return true;
    }
  }
  return false;
}

bool MultiLogRecordProcessor::ForceFlush(std::chrono::microseconds timeout) noexcept
{
  return InternalForceFlush(timeout);
}

bool MultiLogRecordProcessor::Shutdown(std::chrono::microseconds timeout) noexcept
{
  return InternalShutdown(timeout);
}

bool MultiLogRecordProcessor::InternalForceFlush(std::chrono::microseconds timeout) noexcept
{
  bool result = true;
  const opentelemetry::sdk::common::TimeoutBudget budget(timeout);
  for (auto &processor : processors_)
  {
    if (!processor->ForceFlush(budget.Remaining()))
    {
      result = false;
    }
  }
  return result;
}

bool MultiLogRecordProcessor::InternalShutdown(std::chrono::microseconds timeout) noexcept
{
  bool result = true;
  const opentelemetry::sdk::common::TimeoutBudget budget(timeout);
  for (auto &processor : processors_)
  {
    if (!processor->Shutdown(budget.Remaining()))
    {
      result = false;
    }
  }
  return result;
}

}  // namespace logs
}  // namespace sdk

OPENTELEMETRY_END_NAMESPACE
