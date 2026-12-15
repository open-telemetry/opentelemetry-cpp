// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#include "opentelemetry/sdk/trace/samplers/composable_annotating.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "opentelemetry/common/attribute_value.h"
#include "opentelemetry/nostd/span.h"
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

namespace
{

struct AttributeValueCopier
{
  template <class T>
  opentelemetry::common::AttributeValue operator()(T value)
  {
    return value;
  }

  opentelemetry::common::AttributeValue operator()(const char *value)
  {
    return (*this)(nostd::string_view(value));
  }

  opentelemetry::common::AttributeValue operator()(nostd::string_view value)
  {
    auto copy = std::make_shared<std::string>(value.data(), value.size());
    owned->push_back(copy);
    return nostd::string_view(*copy);
  }

  template <class T>
  opentelemetry::common::AttributeValue operator()(nostd::span<const T> values)
  {
    std::shared_ptr<T> copy(new T[values.size()], std::default_delete<T[]>());
    std::copy(values.begin(), values.end(), copy.get());
    owned->push_back(copy);
    return nostd::span<const T>(copy.get(), values.size());
  }

  opentelemetry::common::AttributeValue operator()(nostd::span<const nostd::string_view> values)
  {
    std::shared_ptr<nostd::string_view> copy(new nostd::string_view[values.size()],
                                             std::default_delete<nostd::string_view[]>());
    for (std::size_t i = 0; i < values.size(); ++i)
    {
      copy.get()[i] = nostd::get<nostd::string_view>((*this)(values[i]));
    }
    owned->push_back(copy);
    return nostd::span<const nostd::string_view>(copy.get(), values.size());
  }

  std::vector<std::shared_ptr<void>> *owned;
};

}  // namespace

ComposableAnnotatingSampler::ComposableAnnotatingSampler(
    std::shared_ptr<ComposableSampler> delegate,
    const SamplingIntentAttributes &attributes)
    : delegate_(std::move(delegate)),
      description_("ComposableAnnotatingSampler{" + std::string(delegate_->GetDescription()) + "}")
{
  for (const auto &attribute : attributes)
  {
    attributes_[attribute.first] =
        nostd::visit(AttributeValueCopier{&owned_values_}, attribute.second);
  }
}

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
  if (!intent.attributes_provider)
  {
    intent.attributes_provider = [this]() { return attributes_; };
    return intent;
  }
  intent.attributes_provider = [this, provider = std::move(intent.attributes_provider)]() {
    SamplingIntentAttributes merged = provider();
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
