// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include "opentelemetry/sdk/trace/samplers/composable_annotating.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>

#include "opentelemetry/nostd/string_view.h"
#include "opentelemetry/nostd/variant.h"
#include "opentelemetry/sdk/trace/samplers/composable_sampler.h"
#include "opentelemetry/trace/trace_id.h"
#include "opentelemetry/version.h"

OPENTELEMETRY_BEGIN_NAMESPACE
namespace sdk
{
namespace trace
{

ComposableAnnotatingSampler::ComposableAnnotatingSampler(
    std::shared_ptr<ComposableSampler> delegate,
    SamplingIntentAttributes attributes)
    : delegate_(std::move(delegate)),
      attributes_(std::move(attributes)),
      description_("ComposableAnnotatingSampler{" + std::string(delegate_->GetDescription()) + "}")
{}

SamplingIntent ComposableAnnotatingSampler::GetSamplingIntent(
    const opentelemetry::trace::SpanContext &parent_context,
    opentelemetry::trace::TraceId trace_id,
    nostd::string_view name,
    opentelemetry::trace::SpanKind span_kind,
    const opentelemetry::common::KeyValueIterable &attributes,
    const opentelemetry::trace::SpanContextKeyValueIterable &links) noexcept
{
  SamplingIntent intent =
      delegate_->GetSamplingIntent(parent_context, trace_id, name, span_kind, attributes, links);
  intent.attributes_provider = [this, provider = std::move(intent.attributes_provider)]() {
    SamplingIntentAttributes merged = provider ? provider() : SamplingIntentAttributes{};
    for (const auto &attribute : attributes_)
    {
      merged[attribute.first] = attribute.second;
    }
    return merged;
  };
  return intent;
}

nostd::string_view ComposableAnnotatingSampler::GetDescription() const noexcept
{
  return description_;
}

}  // namespace trace
}  // namespace sdk
OPENTELEMETRY_END_NAMESPACE
