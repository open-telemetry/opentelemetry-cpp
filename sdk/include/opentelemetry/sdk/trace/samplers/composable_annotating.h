// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <memory>
#include <string>

#include "opentelemetry/sdk/trace/samplers/composable_sampler.h"
#include "opentelemetry/version.h"

OPENTELEMETRY_BEGIN_NAMESPACE
namespace sdk
{
namespace trace
{

/**
 * ComposableAnnotatingSampler adds attributes to the spans its delegate keeps.
 *
 * It returns the delegate's SamplingIntent unchanged, except that the
 * configured attributes are merged into the delegate's attributes, taking
 * precedence on key conflicts.
 *
 * String and array attribute values are not copied: the data they reference
 * must outlive the sampler, and the sampler must outlive the SamplingIntents
 * it returns.
 */
class ComposableAnnotatingSampler : public ComposableSampler
{
public:
  ComposableAnnotatingSampler(std::shared_ptr<ComposableSampler> delegate,
                              SamplingIntentAttributes attributes);

  SamplingIntent GetSamplingIntent(
      const opentelemetry::trace::SpanContext &parent_context,
      opentelemetry::trace::TraceId trace_id,
      nostd::string_view name,
      opentelemetry::trace::SpanKind span_kind,
      const opentelemetry::common::KeyValueIterable &attributes,
      const opentelemetry::trace::SpanContextKeyValueIterable &links) noexcept override;

  nostd::string_view GetDescription() const noexcept override;

private:
  std::shared_ptr<ComposableSampler> delegate_;
  SamplingIntentAttributes attributes_;
  std::string description_;
};

}  // namespace trace
}  // namespace sdk
OPENTELEMETRY_END_NAMESPACE
