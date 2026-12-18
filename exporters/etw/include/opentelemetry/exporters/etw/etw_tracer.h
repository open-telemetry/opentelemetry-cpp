// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <algorithm>
#include <atomic>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <vector>

#include "opentelemetry/nostd/shared_ptr.h"
#include "opentelemetry/nostd/string_view.h"
#include "opentelemetry/nostd/unique_ptr.h"
#include "opentelemetry/nostd/variant.h"

#include "opentelemetry/common/key_value_iterable_view.h"

#include "opentelemetry/trace/noop.h"
#include "opentelemetry/trace/span_context_kv_iterable_view.h"
#include "opentelemetry/trace/span_id.h"
#include "opentelemetry/trace/trace_id.h"
#include "opentelemetry/trace/tracer_provider.h"

#include "opentelemetry/sdk/common/empty_attributes.h"
#include "opentelemetry/sdk/trace/exporter.h"
#include "opentelemetry/sdk/trace/samplers/always_on.h"
#include "opentelemetry/sdk/trace/span_status.h"

#include "opentelemetry/exporters/etw/etw_config.h"
#include "opentelemetry/exporters/etw/etw_fields.h"
#include "opentelemetry/exporters/etw/etw_properties.h"
#include "opentelemetry/exporters/etw/etw_provider.h"
#include "opentelemetry/exporters/etw/etw_random_id_generator.h"
#include "opentelemetry/exporters/etw/etw_tail_sampler.h"
#include "opentelemetry/exporters/etw/span_end_properties.h"
#include "opentelemetry/exporters/etw/utils.h"

OPENTELEMETRY_BEGIN_NAMESPACE
namespace exporter
{
namespace etw
{

class Span;

namespace detail
{
template <class SpanType, class TracerType>
nostd::shared_ptr<opentelemetry::trace::Span> MakeSharedSpan(
    TracerType *owner,
    nostd::string_view name,
    const opentelemetry::trace::StartSpanOptions &options,
    std::unique_ptr<opentelemetry::trace::SpanContext> context,
    SpanType *&raw)
{
  auto owned = std::make_shared<SpanType>(*owner, name, options, std::move(context));
  raw        = owned.get();
  return nostd::shared_ptr<opentelemetry::trace::Span>(std::move(owned));
}

template <typename Id, typename Fields>
void SetSpanIdIfChanged(Fields &fields,
                        const Properties &attributes,
                        const std::string &key,
                        const Id &id)
{
  // Generated fields can already override saved IDs, especially with custom key collisions.
  char text[2 * Id::kSize];
  id.ToLowerBase16(text);
  const PropertyValue *effective = nullptr;
  const auto generated           = fields.find(key);
  if (generated != fields.end())
  {
    effective = &(*generated).second;
  }
  else
  {
    const auto saved = attributes.find(key);
    if (saved != attributes.end())
    {
      effective = &saved->second;
    }
  }
  if (effective != nullptr && nostd::holds_alternative<std::string>(*effective))
  {
    const auto &value = nostd::get<std::string>(*effective);
    if (value.size() == sizeof(text) && std::memcmp(value.data(), text, sizeof(text)) == 0)
    {
      return;
    }
  }
  fields[key] = std::string(text, sizeof(text));
}

template <typename T, typename Fields>
void UpdateSpanStatus(T &span, Fields &fields)
{
  span.UpdateStatusFields(fields);
}
}  // namespace detail

/**
 * @brief Template that allows to instantiate new Span object for header-only forward-declared
 * etw::Span type
 *
 * @tparam SpanType     Expected to be etw::Span
 * @tparam TracerType   expected to be etw::Tracer
 * @param objPtr        Pointer to parent
 * @param name          Span Name
 * @param options       Span Options
 * @return              Span instance
 */
template <class SpanType, class TracerType>
SpanType *new_span(TracerType *objPtr,
                   nostd::string_view name,
                   const opentelemetry::trace::StartSpanOptions &options,
                   std::unique_ptr<opentelemetry::trace::SpanContext> spanContext)
{
  return new (std::nothrow) SpanType{*objPtr, name, options, std::move(spanContext)};
}

/**
 * @brief Template that allows to convert etw::Span pointer to smart shared pointer to
 * `opentelemetry::trace::Span`
 * @tparam SpanType     Expected to be etw::Span
 * @param ptr           Pointer to etw::Span
 * @return              Smart shared pointer to `opentelemetry::trace::Span`
 */
template <class SpanType>
nostd::shared_ptr<opentelemetry::trace::Span> to_span_ptr(SpanType *ptr)
{
  return nostd::shared_ptr<opentelemetry::trace::Span>{ptr};
}

class TracerProvider;

/**
 * @brief Utility template for obtaining Span Name
 * @tparam T            etw::Span
 * @param t             instance of etw::Span
 * @return              Span Name
 */
template <class T>
std::string GetName(T &t)
{
  auto sV = t.GetName();
  return std::string(sV.data(), sV.length());
}

/**
 * @brief Utility template to obtain Span start time
 * @tparam T            etw::Span
 * @param t             instance of etw::Span
 * @return              Span Start timestamp
 */
template <class T>
opentelemetry::common::SystemTimestamp GetStartTime(T &t)
{
  return t.GetStartTime();
}

/**
 * @brief Utility template to obtain Span end time
 * @tparam T           etw::Span
 * @param t            instance of etw::Span
 * @return             Span Stop timestamp
 */
template <class T>
opentelemetry::common::SystemTimestamp GetEndTime(T &t)
{
  return t.GetEndTime();
}

class Properties;

/**
 * @brief Utility template to store Attributes on Span
 * @tparam T           etw::Span
 * @param instance     instance of etw::Span
 * @param t            Properties to store as Attributes
 */
template <class T>
void SetSpanAttributes(T &instance, Properties &t)
{
  instance.SetAttributes(t);
}

/**
 * @brief Utility template to obtain Span Attributes
 * @tparam T           etw::Span
 * @param instance     instance of etw::Span
 * @return             ref to Span Attributes
 */
template <class T>
Properties &GetSpanAttributes(T &instance)
{
  return instance.GetAttributes();
}

template <class T>
void UpdateStatus(T &t, Properties &props)
{
  t.UpdateStatus(props);
}

/**
 * @brief Tracer class that allows to send spans to ETW Provider.
 */
class Tracer : public opentelemetry::trace::Tracer,
               public std::enable_shared_from_this<opentelemetry::trace::Tracer>
{
public:
  /**
   * @brief Indicates whether the tracer is closed.
   */
  bool IsClosed() const noexcept { return isClosed_.load(); }

private:
  // Allow TracerProvider to force-construct the ETWProvider singleton ahead
  // of itself; see TracerProvider's constructor for the rationale.
  friend class TracerProvider;

  /**
   * @brief Parent provider of this Tracer
   */
  etw::TracerProvider &tracerProvider_;

  /**
   * @brief ProviderId (Name or GUID)
   */
  std::string provId;

  /**
   * @brief Encoding (Manifest, MessagePack or XML)
   */
  ETWProvider::EventFormat encoding;

  /**
   * @brief Provider Handle
   */
  ETWProvider::Handle &provHandle;

  opentelemetry::trace::TraceId traceId_;

  std::atomic<bool> isClosed_{true};

  /**
   * @brief ETWProvider is a singleton that aggregates all ETW writes.
   * @return
   */
  static ETWProvider &etwProvider()
  {
    static ETWProvider instance;  // C++11 magic static
    return instance;
  }

  /**
   * @brief Internal method that allows to populate Links to other Spans.
   * Span links are in hexadecimal representation, comma-separated in their
   * order of appearance.
   *
   * @param attributes
   * @param links
   */
  virtual void DecorateLinks(Properties &attributes,
                             const opentelemetry::trace::SpanContextKeyValueIterable &links) const
  {
    // Add `SpanLinks` attribute if the list is not empty
    if (links.size())
    {
      bool first = true;
      std::string linksValue;

      // reserve space for all the SpanLinks.
      // A single SpanLink will be outptut as:
      // [{"toSpanId":"9a43c801557f26b7","toTraceId":"ac6cd70ac4bb168a99cb7651b048d965"}]
      // The second and above link output to string are 1 byte less than the first SpanLink.
      const size_t kSingleSpanLinkSizeInBytes = 80;
      linksValue.reserve(kSingleSpanLinkSizeInBytes +
                         (links.size() - 1) * (kSingleSpanLinkSizeInBytes - 1));
      linksValue += "[";

      links.ForEachKeyValue([&](opentelemetry::trace::SpanContext ctx,
                                const opentelemetry::common::KeyValueIterable &) {
        if (first)
        {
          first = false;
          linksValue += "{\"" ETW_FIELD_SPAN_LINKS_TO_SPAN_ID "\":\"";
        }
        else
        {
          linksValue += ",{\"" ETW_FIELD_SPAN_LINKS_TO_SPAN_ID "\":\"";
        }

        linksValue += ToLowerBase16(ctx.span_id());
        linksValue += "\",\"" ETW_FIELD_SPAN_LINKS_TO_TRACE_ID "\":\"";
        linksValue += ToLowerBase16(ctx.trace_id());
        linksValue += "\"}";

        return true;
      });

      linksValue += "]";

      attributes[ETW_FIELD_SPAN_LINKS] = std::move(linksValue);
    }
  }

  /**
   * @brief Allow our friendly etw::Span to end itself on Tracer.
   * @param span
   * @param
   */
  virtual void EndSpan(const Span &span,
                       const opentelemetry::trace::Span *parentSpan = nullptr,
                       const opentelemetry::trace::EndSpanOptions & = {})
  {
    const auto &cfg          = GetConfiguration(tracerProvider_);
    const auto &tail_sampler = GetTailSampler(tracerProvider_);
    const opentelemetry::trace::Span &spanBase =
        reinterpret_cast<const opentelemetry::trace::Span &>(span);

    //  Sample span based on the decision of tail based sampler
    auto sampling_result = const_cast<TailSampler *>(&tail_sampler)->ShouldSample(spanBase);
    if (!sampling_result.IsRecording() || !sampling_result.IsSampled())
    {
      return;
    }
    auto spanContext = spanBase.GetContext();

    // Populate Span with presaved attributes
    Span &currentSpan      = const_cast<Span &>(span);
    const auto &attributes = GetSpanAttributes(currentSpan);
    auto export_span       = [&](auto &evt) {
      if (cfg.enableActivityTracking)
      {
        evt[ETW_FIELD_NAME] = GetName(span);
      }

      if (cfg.enableSpanId)
      {
        detail::SetSpanIdIfChanged(evt, attributes, ETW_FIELD_SPAN_ID, spanContext.span_id());
      }

      if (cfg.enableTraceId)
      {
        detail::SetSpanIdIfChanged(evt, attributes, ETW_FIELD_TRACE_ID, spanContext.trace_id());
      }

      // Populate ActivityId if enabled
      GUID ActivityId;
      LPGUID ActivityIdPtr = nullptr;
      if (cfg.enableActivityId)
      {
        if (CopySpanIdToActivityId(spanBase.GetContext().span_id(), ActivityId))
        {
          ActivityIdPtr = &ActivityId;
        }
      }

      // Populate RelatedActivityId if enabled
      GUID RelatedActivityId;
      LPGUID RelatedActivityIdPtr = nullptr;
      if (cfg.enableRelatedActivityId)
      {
        if (parentSpan != nullptr)
        {
          if (CopySpanIdToActivityId(parentSpan->GetContext().span_id(), RelatedActivityId))
          {
            RelatedActivityIdPtr = &RelatedActivityId;
          }
        }
      }

      auto write_event = [&](uint8_t opcode) {
        WriteSpanEvent(evt, attributes, ActivityIdPtr, RelatedActivityIdPtr, opcode);
      };

      if (cfg.enableActivityTracking)
      {
        // TODO: check what EndSpanOptions should be supported for this exporter.
        // The only option available currently (end_steady_time) does not apply.
        //
        // This event on Span Stop enables generation of "non-transactional"
        // OpCode=Stop in alignment with TraceLogging Activity "EventSource"
        // spec.
        write_event(2);
      }

      {
        // Now since the span has ended, we need to emit the "Span" event that
        // contains the entire span information, attributes, time, etc. on it.
        evt[ETW_FIELD_NAME]         = ETW_VALUE_SPAN;
        evt[ETW_FIELD_PAYLOAD_NAME] = GetName(span);

        // Add timing details in ISO8601 format, which adequately represents
        // the actual time, taking Timezone into consideration. This is NOT
        // local time, but rather UTC time (Z=0).
        std::chrono::system_clock::time_point startTime = GetStartTime(currentSpan);
        std::chrono::system_clock::time_point endTime   = GetEndTime(currentSpan);
        int64_t startTimeNs =
            std::chrono::duration_cast<std::chrono::nanoseconds>(startTime.time_since_epoch())
                .count();
        int64_t endTimeNs =
            std::chrono::duration_cast<std::chrono::nanoseconds>(endTime.time_since_epoch())
                .count();

        // It may be more optimal to enable passing timestamps as UTC nanoseconds
        // since Unix epoch instead of string, but that implies additional tooling
        // is needed to convert it, rendering it NOT human-readable.
        evt[ETW_FIELD_STARTTIME] = utils::formatUtcTimestampNsAsISO8601(startTimeNs);
#ifdef ETW_FIELD_ENDTTIME
        // ETW has its own precise timestamp at envelope layer for every event.
        // However, in some scenarios it is easier to deal with ISO8601 strings.
        // In that case we convert the app-created timestamp and place it into
        // Payload[$ETW_FIELD_TIME] field. The option configurable at compile-time.
        evt[ETW_FIELD_ENDTTIME] = utils::formatUtcTimestampNsAsISO8601(endTimeNs);
#endif
        // Duration of Span in nanoseconds
        evt[ETW_FIELD_DURATION] = endTimeNs - startTimeNs;
        // Presently we assume that all spans are server spans
        evt[ETW_FIELD_SPAN_KIND] = uint32_t(opentelemetry::trace::SpanKind::kServer);
        detail::UpdateSpanStatus(currentSpan, evt);
        write_event(0);
      }
    };

#if defined(ENABLE_ENV_PROPERTIES)
    Properties evt                = attributes;
    Properties env_properties_env = {};
    if (evt.size() > 0)
    {
      bool has_customer_attribute        = false;
      nlohmann::json env_properties_json = nlohmann::json::object();
      for (auto &kv : evt)
      {
        nostd::string_view key = kv.first.data();
        if (key == ETW_FIELD_NAME || key == ETW_FIELD_SPAN_ID || key == ETW_FIELD_TRACE_ID ||
            key == ETW_FIELD_SPAN_PARENTID)
        {
          env_properties_env[key.data()] = kv.second;
        }
        else
        {
          utils::PopulateAttribute(env_properties_json, key, kv.second);
          has_customer_attribute = true;
        }
      }
      if (has_customer_attribute)
      {
        env_properties_env[ETW_FIELD_ENV_PROPERTIES] = env_properties_json.dump();
        evt                                          = std::move(env_properties_env);
      }
    }
    export_span(evt);
#else
    if (encoding == ETWProvider::ETW_MANIFEST)
    {
      detail::SpanEndProperties fields;
      export_span(fields);
    }
    else
    {
      // Serializer mutations must survive the Stop and final Span writes.
      Properties evt = attributes;
      export_span(evt);
    }
#endif
  }

private:
  void WriteSpanEvent(Properties &evt,
                      const Properties &attributes,
                      LPCGUID activityId,
                      LPCGUID relatedActivityId,
                      uint8_t opcode)
  {
#if defined(ENABLE_ENV_PROPERTIES)
    (void)attributes;
    etwProvider().write(provHandle, evt, activityId, relatedActivityId, opcode, encoding);
#else
    etwProvider().write(provHandle, evt, activityId, relatedActivityId, opcode, encoding,
                        attributes);
#endif
  }

  void WriteSpanEvent(detail::SpanEndProperties &fields,
                      const Properties &attributes,
                      LPCGUID activityId,
                      LPCGUID relatedActivityId,
                      uint8_t opcode)
  {
    etwProvider().writeSpan(provHandle, fields, attributes, activityId, relatedActivityId, opcode);
  }

  const opentelemetry::trace::TraceId &trace_id() { return traceId_; }

  friend class Span;

public:
  /**
   * @brief Tracer constructor
   * @param parent Parent TraceProvider
   * @param providerId ProviderId - Name or GUID
   * @param encoding ETW encoding format to use.
   */
  Tracer(etw::TracerProvider &parent,
         nostd::string_view providerId     = "",
         ETWProvider::EventFormat encoding = ETWProvider::EventFormat::ETW_MANIFEST)
      : opentelemetry::trace::Tracer(),
        tracerProvider_(parent),
        provId(providerId.data(), providerId.size()),
        encoding(encoding),
        provHandle(etwProvider().open(provId, encoding))
  {
    isClosed_.store(false);
    traceId_ = GetIdGenerator(tracerProvider_).GenerateTraceId();
  }
  /**
   * @brief Start Span
   * @param name Span name
   * @param attributes Span attributes
   * @param links Span links
   * @param options Span options
   * @return
   */
  nostd::shared_ptr<opentelemetry::trace::Span> StartSpan(
      nostd::string_view name,
      const opentelemetry::common::KeyValueIterable &attributes,
      const opentelemetry::trace::SpanContextKeyValueIterable &links,
      const opentelemetry::trace::StartSpanOptions &options = {}) noexcept override
  {
    // If RTTI is enabled by compiler, the below code modifies the attributes object passed as arg,
    // which is sometime not desirable, set OPENTELEMETRY_NOT_USE_RTTI in application
    // to avoid using RTTI in that case in below set of code.
#if !defined OPENTELEMETRY_RTTI_ENABLED || defined OPENTELEMETRY_NOT_USE_RTTI
    Properties evtCopy = attributes;
    return StartSpan(name, evtCopy, links, options);
#else  // OPENTELEMETRY_RTTI_ENABLED is defined
    opentelemetry::common::KeyValueIterable &attribs =
        const_cast<opentelemetry::common::KeyValueIterable &>(attributes);
    Properties *evt = dynamic_cast<Properties *>(&attribs);
    if (evt != nullptr)
    {
      // Pass as a reference to original modifyable collection without creating a copy
      return StartSpan(name, *evt, links, options);
    }
    Properties evtCopy = attributes;
    return StartSpan(name, evtCopy, links, options);
#endif
  }

  /**
   * @brief Start Span
   * @param name Span name
   * @param attributes Span attributes
   * @param links Span links
   * @param options Span options
   * @return
   */
  virtual nostd::shared_ptr<opentelemetry::trace::Span> StartSpan(
      nostd::string_view name,
      Properties &evt,
      const opentelemetry::trace::SpanContextKeyValueIterable &links,
      const opentelemetry::trace::StartSpanOptions &options = {}) noexcept
  {
    const auto &cfg = GetConfiguration(tracerProvider_);

    // Parent Context:
    // - either use current span
    // - or attach to parent SpanContext specified in options
    auto parentContext = [&]() {
      if (nostd::holds_alternative<opentelemetry::trace::SpanContext>(options.parent))
      {
        const auto &explicitParent = nostd::get<opentelemetry::trace::SpanContext>(options.parent);
        if (explicitParent.IsValid())
        {
          return explicitParent;
        }
      }
      // Avoid constructing a DefaultSpan when there is no active span.
      auto current = opentelemetry::context::RuntimeContext::GetCurrent();
      auto value   = current.GetValue(opentelemetry::trace::kSpanKey);
      if (const auto *active = nostd::get_if<nostd::shared_ptr<opentelemetry::trace::Span>>(&value))
      {
        return (*active)->GetContext();
      }
      return opentelemetry::trace::SpanContext::GetInvalid();
    }();
    auto traceId = parentContext.IsValid() ? parentContext.trace_id() : traceId_;

    // Sampling based on attributes is not supported for now, so passing empty below.
    // Keep the existing sampler input, but do not allocate it for every span.
    static const std::map<std::string, int> emptyAttributes = {{}};
    opentelemetry::sdk::trace::SamplingResult sampling_result =
        GetSampler(tracerProvider_)
            .ShouldSample(parentContext, traceId, name, options.kind,
                          opentelemetry::common::KeyValueIterableView<std::map<std::string, int>>(
                              emptyAttributes),
                          links);

    opentelemetry::trace::TraceFlags traceFlags =
        sampling_result.decision == opentelemetry::sdk::trace::Decision::DROP
            ? opentelemetry::trace::TraceFlags{}
            : opentelemetry::trace::TraceFlags{opentelemetry::trace::TraceFlags::kIsSampled};

    auto spanContext =
        std::unique_ptr<opentelemetry::trace::SpanContext>(new opentelemetry::trace::SpanContext(
            traceId, GetIdGenerator(tracerProvider_).GenerateSpanId(), traceFlags, false,
            sampling_result.trace_state ? sampling_result.trace_state
            : parentContext.IsValid()   ? parentContext.trace_state()
                                        : opentelemetry::trace::TraceState::GetDefault()));

    if (sampling_result.decision == sdk::trace::Decision::DROP)
    {
      auto noopSpan = nostd::shared_ptr<opentelemetry::trace::Span>{
          new (std::nothrow) opentelemetry::trace::NoopSpan(std::move(spanContext))};
      return noopSpan;
    }

    // Populate Etw.RelatedActivityId at envelope level if enabled
    GUID RelatedActivityId;
    LPCGUID RelatedActivityIdPtr = nullptr;
    if (cfg.enableAutoParent)
    {
      if (cfg.enableRelatedActivityId)
      {
        if (CopySpanIdToActivityId(parentContext.span_id(), RelatedActivityId))
        {
          RelatedActivityIdPtr = &RelatedActivityId;
        }
      }
    }

    // This template pattern allows us to forward-declare the etw::Span,
    // create an instance of it, then assign it to tracer::Span result.
    Span *currentSpan = nullptr;
    auto result = detail::MakeSharedSpan<Span, Tracer>(this, name, options, std::move(spanContext),
                                                       currentSpan);

    // Decorate with additional standard fields
    std::string eventName = name.data();

    // Populate Etw.EventName attribute at envelope level
    evt[ETW_FIELD_NAME] = eventName;

    // Populate Payload["SpanId"] attribute
    // Populate Payload["ParentSpanId"] attribute if parent Span is valid
    if (cfg.enableSpanId)
    {
      if (parentContext.IsValid())
      {
        evt[ETW_FIELD_SPAN_PARENTID] = ToLowerBase16(parentContext.span_id());
      }
      evt[ETW_FIELD_SPAN_ID] = ToLowerBase16(result.get()->GetContext().span_id());
    }

    // Populate Etw.Payload["TraceId"] attribute
    if (cfg.enableTraceId)
    {
      evt[ETW_FIELD_TRACE_ID] = ToLowerBase16(result.get()->GetContext().trace_id());
    }

    // Populate Etw.ActivityId at envelope level if enabled
    GUID ActivityId;
    LPCGUID ActivityIdPtr = nullptr;
    if (cfg.enableActivityId)
    {
      if (CopySpanIdToActivityId(result.get()->GetContext().span_id(), ActivityId))
      {
        ActivityIdPtr = &ActivityId;
      }
    }

    // Links
    DecorateLinks(evt, links);

    // Remember Span attributes to be passed down to ETW on Span end
    SetSpanAttributes(*currentSpan, evt);

    if (cfg.enableActivityTracking)
    {
      // TODO: add support for options that are presently ignored :
      // - options.kind
      // - options.start_steady_time
      // - options.start_system_time
      etwProvider().write(provHandle, evt, ActivityIdPtr, RelatedActivityIdPtr, 1, encoding);
    }

    return result;
  }

#if OPENTELEMETRY_ABI_VERSION_NO >= 2
  /**
   * Reports if the tracer is enabled or not. A disabled tracer will not create spans.
   * Note: The etw_tracer currently does not accept a TracerConfig and can therefore not be disabled
   * based on the instrumentation scope.
   *
   * The instrumentation authors should call this method before creating a spans to
   * potentially avoid performing computationally expensive operations for disabled tracers.
   *
   * @since ABI_VERSION 2
   */
  virtual bool Enabled() const noexcept { return true; }
#endif

#if OPENTELEMETRY_ABI_VERSION_NO == 1
  /**
   * @brief Force flush data to Tracer, spending up to given amount of microseconds to flush.
   * NOTE: this method has no effect for the realtime streaming Tracer.
   *
   * @param timeout Allow Tracer to drop data if timeout is reached
   * @return
   */
  void ForceFlushWithMicroseconds(uint64_t) noexcept override {}

  /**
   * @brief Close tracer, spending up to given amount of microseconds to flush and close.
   * NOTE: This method decrements the reference count on current ETW Provider Handle and
   * closes it if reference count on that provider handle is zero.
   *
   * @param  timeout Allow Tracer to drop data if timeout is reached.
   * @return
   */
  void CloseWithMicroseconds(uint64_t) noexcept override
  {
    // Close once only
    if (!isClosed_.exchange(true))
    {
      etwProvider().close(provHandle);
    }
  }
#endif

  /**
   * @brief Add event data to span associated with tracer.
   * @param span Parent span.
   * @param name Event name.
   * @param timestamp Event timestamp.
   * @param attributes Event attributes.
   * @return
   */
  void AddEvent(opentelemetry::trace::Span &span,
                opentelemetry::nostd::string_view name,
                opentelemetry::common::SystemTimestamp timestamp,
                const opentelemetry::common::KeyValueIterable &attributes) noexcept
  {
    // If RTTI is enabled by compiler, the below code modifies the attributes object passed as arg,
    // which is sometime not desirable, set OPENTELEMETRY_NOT_USE_RTTI in application
    // to avoid using RTTI in that case in below set of code.
#if !defined OPENTELEMETRY_RTTI_ENABLED || defined OPENTELEMETRY_NOT_USE_RTTI
    // Pass a copy converted to Properties object on stack
    Properties evtCopy = attributes;
    return AddEvent(span, name, timestamp, evtCopy);
#else  // OPENTELEMETRY_RTTI_ENABLED is defined
    opentelemetry::common::KeyValueIterable &attribs =
        const_cast<opentelemetry::common::KeyValueIterable &>(attributes);
    Properties *evt = dynamic_cast<Properties *>(&attribs);
    if (evt != nullptr)
    {
      // Pass as a reference to original modifyable collection without creating a copy
      return AddEvent(span, name, timestamp, *evt);
    }
    Properties evtCopy = attributes;
    return AddEvent(span, name, timestamp, evtCopy);
#endif
  }

  /**
   * @brief Add event data to span associated with tracer.
   * @param span Parent span.
   * @param name Event name.
   * @param timestamp Event timestamp.
   * @param attributes Event attributes.
   * @return
   */
  void AddEvent(opentelemetry::trace::Span &span,
                opentelemetry::nostd::string_view name,
                opentelemetry::common::SystemTimestamp timestamp,
                Properties &evt) noexcept
  {
    // TODO: respect originating timestamp. Do we need to reserve
    // a special 'Timestamp' field or is it an overkill? The delta
    // between when `AddEvent` API is called and when ETW layer
    // timestamp is appended is nanos- to micros-, thus handling
    // the explicitly provided timestamp is only necessary in case
    // if a process wants to submit back-dated or future-dated
    // timestamp. Unless there is a strong ask from any ETW customer
    // to have it, this feature (custom timestamp) remains unimplemented.
    (void)timestamp;

    const auto &cfg = GetConfiguration(tracerProvider_);

    evt[ETW_FIELD_NAME] = name.data();

    const auto &spanContext = span.GetContext();
    if (cfg.enableSpanId)
    {
      evt[ETW_FIELD_SPAN_ID] = ToLowerBase16(spanContext.span_id());
    }

    if (cfg.enableTraceId)
    {
      evt[ETW_FIELD_TRACE_ID] = ToLowerBase16(spanContext.trace_id());
    }

    LPGUID ActivityIdPtr = nullptr;
    GUID ActivityId;
    if (cfg.enableActivityId)
    {
      if (CopySpanIdToActivityId(spanContext.span_id(), ActivityId))
      {
        ActivityIdPtr = &ActivityId;
      }
    }

#ifdef HAVE_FIELD_TIME
    {
      auto timeNow        = std::chrono::system_clock::now().time_since_epoch();
      auto nanosecs       = std::chrono::duration_cast<std::chrono::nanoseconds>(timeNow).count();
      evt[ETW_FIELD_TIME] = utils::formatUtcTimestampNsAsISO8601(nanosecs);
    }
#endif

    etwProvider().write(provHandle, evt, ActivityIdPtr, nullptr, 0, encoding);
  }

  /**
   * @brief Add event data to span associated with tracer.
   * @param span Span.
   * @param name Event name.
   * @param timestamp Event timestamp.
   * @return
   */
  void AddEvent(opentelemetry::trace::Span &span,
                opentelemetry::nostd::string_view name,
                opentelemetry::common::SystemTimestamp timestamp) noexcept
  {
    AddEvent(span, name, timestamp, sdk::GetEmptyAttributes());
  }

  /**
   * @brief Add event data to span associated with tracer.
   * @param span Spab.
   * @param name Event name.
   */
  void AddEvent(opentelemetry::trace::Span &span, nostd::string_view name)
  {
    AddEvent(span, name, std::chrono::system_clock::now(), sdk::GetEmptyAttributes());
  }

  /**
   * @brief Tracer destructor.
   */
  virtual ~Tracer()
  {
#if OPENTELEMETRY_ABI_VERSION_NO == 1
    CloseWithMicroseconds(0);
#else
    // Close once only
    if (!isClosed_.exchange(true))
    {
      etwProvider().close(provHandle);
    }
#endif
  }
};

/**
 * @brief etw::Span allows to send event data to ETW listener.
 */
class Span : public opentelemetry::trace::Span
{
protected:
  friend class Tracer;

  /**
   * @brief Span properties are attached on "Span" event on end of Span.
   */
  Properties attributes_;

  opentelemetry::common::SystemTimestamp start_time_;
  opentelemetry::common::SystemTimestamp end_time_;

  opentelemetry::trace::StatusCode status_code_{opentelemetry::trace::StatusCode::kUnset};
  std::string status_description_;

  /**
   * @brief Owner Tracer of this Span
   */
  Tracer &owner_;

  /**
   * @brief Span name.
   */
  std::string name_;

  /**
   * @brief Attribute indicating that the span has ended.
   */
  std::atomic<bool> has_ended_{false};

  /**
   * @brief Attribute indicating that the span has started.
   */
  std::atomic<bool> has_started_{false};

  /**
   * @brief Parent Span of this nested Span (optional)
   */
  Span *parent_{nullptr};

  /**
   * @brief Get Parent Span of this nested Span.
   * @return Pointer to Parent or nullptr if no Parent.
   */
  Span *GetParent() const { return parent_; }

  std::unique_ptr<opentelemetry::trace::SpanContext> context_;

private:
  template <typename T, typename Fields>
  friend void detail::UpdateSpanStatus(T &span, Fields &fields);

  template <typename Fields>
  void UpdateStatusFields(Fields &evt)
  {
    /* Should we avoid populating this extra field if status is unset? */
    if ((status_code_ == opentelemetry::trace::StatusCode::kUnset) ||
        (status_code_ == opentelemetry::trace::StatusCode::kOk))
    {
      evt[ETW_FIELD_SUCCESS]       = "True";
      evt[ETW_FIELD_STATUSCODE]    = uint32_t(status_code_);
      evt[ETW_FIELD_STATUSMESSAGE] = status_description_;
    }
    else
    {
      evt[ETW_FIELD_SUCCESS]       = "False";
      evt[ETW_FIELD_STATUSCODE]    = uint32_t(status_code_);
      evt[ETW_FIELD_STATUSMESSAGE] = status_description_;
    }
  }

public:
  /**
   * @brief Update Properties object with current Span status
   * @param evt
   */
  void UpdateStatus(Properties &evt) { UpdateStatusFields(evt); }

  /**
   * @brief Get start time of this Span.
   * @return
   */
  opentelemetry::common::SystemTimestamp GetStartTime() { return start_time_; }

  /**
   * @brief Get end time of this Span.
   * @return
   */
  opentelemetry::common::SystemTimestamp GetEndTime() { return end_time_; }

  /**
   * @brief Get Span Name.
   * @return Span Name.
   */
  nostd::string_view GetName() const { return nostd::string_view{name_.data(), name_.size()}; }

  /**
   * @brief Span constructor
   * @param owner Owner Tracer
   * @param name Span name
   * @param options Span options
   * @param parent Parent Span (optional)
   * @return
   */
  Span(Tracer &owner,
       nostd::string_view name,
       const opentelemetry::trace::StartSpanOptions &options,
       std::unique_ptr<opentelemetry::trace::SpanContext> spanContext,
       Span *parent = nullptr) noexcept
      : opentelemetry::trace::Span(),
        start_time_(std::chrono::system_clock::now()),
        owner_(owner),
        name_(name.data(), name.size()),
        context_(std::move(spanContext)),
        parent_(parent)
  {
    UNREFERENCED_PARAMETER(options);
  }

  /**
   * @brief Span Destructor
   */
  ~Span() { End(); }

  /**
   * @brief Add named event with no attributes.
   * @param name Event name.
   * @return
   */
  void AddEvent(nostd::string_view name) noexcept override { owner_.AddEvent(*this, name); }

  /**
   * @brief Add named event with custom timestamp.
   * @param name
   * @param timestamp
   * @return
   */
  void AddEvent(nostd::string_view name,
                opentelemetry::common::SystemTimestamp timestamp) noexcept override
  {
    owner_.AddEvent(*this, name, timestamp);
  }

  /**
   * @brief Add named event with custom timestamp and attributes.
   * @param name Event name.
   * @param timestamp Event timestamp.
   * @param attributes Event attributes.
   * @return
   */
  void AddEvent(opentelemetry::nostd::string_view name,
                opentelemetry::common::SystemTimestamp timestamp,
                const opentelemetry::common::KeyValueIterable &attributes) noexcept override
  {
    owner_.AddEvent(*this, name, timestamp, attributes);
  }

#if OPENTELEMETRY_ABI_VERSION_NO >= 2

  /**
   * Add link (ABI).
   *
   * See comments about sampling in @ref opentelemetry::trace::Span
   *
   * @since ABI_VERSION 2
   */
  void AddLink(const trace::SpanContext & /*target*/,
               const common::KeyValueIterable & /*attrs*/) noexcept override
  {
    // FIXME: What to do with links?
  }

  /**
   * Add links (ABI).
   *
   * See comments about sampling in @ref opentelemetry::trace::Span
   *
   * @since ABI_VERSION 2
   */
  void AddLinks(const trace::SpanContextKeyValueIterable & /*links*/) noexcept override
  {
    // FIXME: What to do with links?
  }
#endif

  /**
   * @brief Set Span status
   * @param code Span status code.
   * @param description Span description.
   * @return
   */
  void SetStatus(opentelemetry::trace::StatusCode code,
                 nostd::string_view description) noexcept override
  {
    const auto transition =
        sdk::trace::detail::ApplyStatusTransition(status_code_, code, description);
    if (!transition.accepted)
    {
      return;
    }

    status_code_ = transition.code;
    status_description_.assign(transition.description.data(), transition.description.size());
  }

  opentelemetry::trace::StatusCode GetStatus() { return status_code_; }

  void SetAttributes(const Properties &attributes) { attributes_ = attributes; }

  /**
   * @brief Obtain span attributes specified at Span start.
   * NOTE: please consider that this method is NOT thread-safe.
   *
   * @return ref to Properties collection
   */
  Properties &GetAttributes() { return attributes_; }

  /**
   * @brief Sets an attribute on the Span. If the Span previously contained a mapping
   * for the key, the old value is replaced.
   *
   * @param key
   * @param value
   * @return
   */
  void SetAttribute(nostd::string_view key,
                    const opentelemetry::common::AttributeValue &value) noexcept override
  {
    // don't override fields propagated from span data.
    if (key == ETW_FIELD_NAME || key == ETW_FIELD_SPAN_ID || key == ETW_FIELD_TRACE_ID ||
        key == ETW_FIELD_SPAN_PARENTID)
    {
      return;
    }
    attributes_[std::string{key}].FromAttributeValue(value);
  }

  /**
   * @brief Update Span name.
   *
   * NOTE: this method is a no-op for streaming implementation.
   * We cannot change the Span name after it started streaming.
   *
   * @param name
   * @return
   */
  void UpdateName(nostd::string_view) noexcept override
  {
    // We can't do that!
    // name_ = name;
  }

  /**
   * @brief End Span.
   * @param EndSpanOptions
   * @return
   */
  void End(const opentelemetry::trace::EndSpanOptions &options = {}) noexcept override
  {
    // TODO - explicitly setting end_time as 0 is not supported, and would be changed to
    // current_time.
    if (options.end_steady_time.time_since_epoch().count() == 0)
    {
      end_time_ = std::chrono::system_clock::now();
    }
    else
    {
      end_time_ =
          opentelemetry::common::SystemTimestamp(options.end_steady_time.time_since_epoch());
    }

    if (!has_ended_.exchange(true))
    {
      owner_.EndSpan(*this, parent_, options);
    }
  }

  /**
   * @brief Obtain SpanContext
   * @return
   */
  opentelemetry::trace::SpanContext GetContext() const noexcept override { return *context_.get(); }

  /**
   * @brief Check if Span is recording data.
   * @return
   */
  bool IsRecording() const noexcept override
  {
    // For streaming implementation this should return the state of ETW Listener.
    // In certain unprivileged environments, ex. containers, it is impossible
    // to determine if a listener is registered. Thus, we always return true.
    return true;
  }

  virtual void SetToken(nostd::unique_ptr<context::Token> &&token) noexcept
  {
    // TODO: not implemented
    UNREFERENCED_PARAMETER(token);
  }

  /// <summary>
  /// Get Owner tracer of this Span
  /// </summary>
  /// <returns></returns>
  opentelemetry::trace::Tracer &tracer() const noexcept { return this->owner_; }
};

/**
 * @brief ETW TracerProvider
 */
class TracerProvider : public opentelemetry::trace::TracerProvider
{
public:
  /**
   * @brief TracerProvider options supplied during initialization.
   */
  TelemetryProviderConfiguration config_;

  /**
   * @brief Sampler configured
   *
   */
  std::unique_ptr<sdk::trace::Sampler> sampler_;

  /**
   * @brief Sampler configured
   *
   */
  std::unique_ptr<opentelemetry::exporter::etw::TailSampler> tail_sampler_;

  /**
   * @brief IdGenerator for trace_id and span_id
   *
   */
  std::unique_ptr<sdk::trace::IdGenerator> id_generator_;

  /**
   * @brief Construct instance of TracerProvider with given options
   * @param options Configuration options
   */
  TracerProvider(
      TelemetryProviderOptions options,
      std::unique_ptr<sdk::trace::Sampler> sampler =
          std::unique_ptr<sdk::trace::AlwaysOnSampler>(new sdk::trace::AlwaysOnSampler),
      std::unique_ptr<sdk::trace::IdGenerator> id_generator =
          std::unique_ptr<opentelemetry::sdk::trace::IdGenerator>(
              new sdk::trace::ETWRandomIdGenerator()),
      std::unique_ptr<opentelemetry::exporter::etw::TailSampler> tail_sampler =
          std::unique_ptr<opentelemetry::exporter::etw::TailSampler>(new AlwaysOnTailSampler()))
      : opentelemetry::trace::TracerProvider(),
        sampler_{std::move(sampler)},
        id_generator_{std::move(id_generator)},
        tail_sampler_{std::move(tail_sampler)}
  {
    // Force-initialize the process-wide ETWProvider singleton -- and its
    // internal providers() map (lazily created on first ETWProvider method
    // call) -- before this TracerProvider finishes constructing. Static
    // destruction is reverse-of-construction order, so initializing both
    // here guarantees that they outlive this provider's tracer cache:
    // cached Tracer destructors call etwProvider().close(provHandle), and
    // provHandle is a reference into that providers() map. Without this,
    // either singleton could be destroyed first, leaving cached Tracer
    // destructors with dangling state at process shutdown (#3849).
    (void)Tracer::etwProvider().is_registered(std::string{});

    // By default we ensure that all events carry their with TraceId and SpanId
    GetOption(options, "enableTraceId", config_.enableTraceId, true);
    GetOption(options, "enableSpanId", config_.enableSpanId, true);

    // Backwards-compatibility option that allows to reuse ETW-specific parenting described here:
    // https://docs.microsoft.com/en-us/uwp/api/windows.foundation.diagnostics.loggingoptions.relatedactivityid
    // https://docs.microsoft.com/en-us/windows/win32/api/evntprov/nf-evntprov-eventwritetransfer

    // Emit separate events compatible with TraceLogging Activity/Start and Activity/Stop
    // format for every Span emitted.
    GetOption(options, "enableActivityTracking", config_.enableActivityTracking, false);

    // Map current `SpanId` to ActivityId - GUID that uniquely identifies this activity. If NULL,
    // ETW gets the identifier from the thread local storage. For details on getting this
    // identifier, see EventActivityIdControl.
    GetOption(options, "enableActivityId", config_.enableActivityId, false);

    // Map parent `SpanId` to RelatedActivityId -  Activity identifier from the previous
    // component. Use this parameter to link your component's events to the previous component's
    // events.
    GetOption(options, "enableRelatedActivityId", config_.enableRelatedActivityId, false);

    // When a new Span is started, the current span automatically becomes its parent.
    GetOption(options, "enableAutoParent", config_.enableAutoParent, false);

    // Determines what encoding to use for ETW events: TraceLogging Dynamic, MsgPack, XML, etc.
    config_.encoding = GetEncoding(options);
  }

  TracerProvider()
      : opentelemetry::trace::TracerProvider(),
        sampler_{std::unique_ptr<sdk::trace::AlwaysOnSampler>(new sdk::trace::AlwaysOnSampler)},
        id_generator_{std::unique_ptr<opentelemetry::sdk::trace::IdGenerator>(
            new sdk::trace::ETWRandomIdGenerator())},
        tail_sampler_{
            std::unique_ptr<opentelemetry::exporter::etw::TailSampler>(new AlwaysOnTailSampler())}
  {
    // Force-initialize the process-wide ETWProvider singleton -- and its
    // internal providers() map (lazily created on first ETWProvider method
    // call) -- before this TracerProvider finishes constructing. Static
    // destruction is reverse-of-construction order, so initializing both
    // here guarantees that they outlive this provider's tracer cache:
    // cached Tracer destructors call etwProvider().close(provHandle), and
    // provHandle is a reference into that providers() map. Without this,
    // either singleton could be destroyed first, leaving cached Tracer
    // destructors with dangling state at process shutdown (#3849).
    (void)Tracer::etwProvider().is_registered(std::string{});

    config_.enableTraceId           = true;
    config_.enableSpanId            = true;
    config_.enableActivityId        = false;
    config_.enableActivityTracking  = false;
    config_.enableRelatedActivityId = false;
    config_.enableAutoParent        = false;
    config_.encoding                = ETWProvider::EventFormat::ETW_MANIFEST;
  }

  /**
   * @brief Cache of Tracers handed out by GetTracer(), keyed by name.
   *
   * The ETW Span class stores its parent Tracer as a raw reference
   * (Tracer &owner_); if the only strong refcount on the Tracer is the
   * nostd::shared_ptr returned by GetTracer(), the Tracer is destroyed
   * as soon as the caller drops it, leaving every Span derived from it
   * with a dangling owner_ that crashes on End(). Cache here so the
   * provider keeps the Tracer alive as long as it is alive itself,
   * matching the lifetime contract used by sdk::trace::TracerProvider.
   *
   * Growth: this cache is unbounded by design and mirrors
   * sdk::trace::TracerProvider's tracers_ vector. Eviction is unsafe
   * because the ETW Span stores its parent Tracer by raw reference, so
   * dropping a Tracer that still has outstanding Spans would
   * re-introduce the use-after-free this cache exists to prevent.
   *
   * In practice the cache stays small because the ETW exporter is
   * designed around "one Tracer per ETW provider name, reused for the
   * process/component lifetime" -- and Windows itself caps the number
   * of registered ETW providers per process well below any RAM concern.
   */
  std::map<std::string, std::shared_ptr<opentelemetry::trace::Tracer>> tracers_;
  std::mutex tracers_lock_;

  /**
   * @brief Obtain ETW Tracer.
   * @param name ProviderId (instrumentation name) - Name or GUID
   *
   * @param args Additional arguments that controls `codec` of the provider.
   * Possible values are:
   * - "ETW"            - 'classic' Trace Logging Dynamic manifest ETW events.
   * - "MSGPACK"        - MessagePack-encoded binary payload ETW events.
   * - "XML"            - XML events (reserved for future use)
   * @return
   */
  nostd::shared_ptr<opentelemetry::trace::Tracer> GetTracer(
      nostd::string_view name,
      nostd::string_view args       = "",
      nostd::string_view schema_url = ""
#if OPENTELEMETRY_ABI_VERSION_NO >= 2
      ,
      // FIXME: This is a temporary workaround to avoid breaking compiling.
      const common::KeyValueIterable * /*attributes*/ = nullptr
#endif
      ) noexcept override
  {
    UNREFERENCED_PARAMETER(args);
    UNREFERENCED_PARAMETER(schema_url);
    ETWProvider::EventFormat evtFmt = config_.encoding;
    // Cache Tracers by name. The exporter Span class holds a raw
    // Tracer& as owner_, so the Tracer must live at least as long as
    // the longest-lived Span derived from it. Without caching, each
    // GetTracer() call mints a fresh heap Tracer that is destroyed the
    // moment the caller drops the returned shared_ptr, orphaning any
    // outstanding Spans (use-after-free in Span::End()).
    std::lock_guard<std::mutex> lock(tracers_lock_);
    auto &cached = tracers_[std::string{name.data(), name.size()}];
    if (!cached)
    {
      cached.reset(new (std::nothrow) Tracer(*this, name, evtFmt));
    }
    return nostd::shared_ptr<opentelemetry::trace::Tracer>{cached};
  }
};

}  // namespace etw
}  // namespace exporter
OPENTELEMETRY_END_NAMESPACE
