/*
 * Copyright The OpenTelemetry Authors
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * DO NOT EDIT, this is an Auto-generated file from:
 * buildscripts/semantic-convention/templates/registry/semantic_attributes-h.j2
 */

#pragma once

#include "opentelemetry/common/macros.h"
#include "opentelemetry/version.h"

OPENTELEMETRY_BEGIN_NAMESPACE
namespace semconv
{
namespace rabbitmq
{

/**
  The RabbitMQ cluster name, obtained from the broker metadata exposed through the RabbitMQ client
  API. <p> RabbitMQ derives the default <a
  href="https://www.rabbitmq.com/docs/configure#cluster-name">cluster name</a> from the first node
  in the cluster.
 */
static constexpr const char *kRabbitmqClusterName = "rabbitmq.cluster.name";

/**
  RabbitMQ message routing key.
 */
static constexpr const char *kRabbitmqDestinationRoutingKey = "rabbitmq.destination.routing_key";

/**
  RabbitMQ message delivery tag
 */
static constexpr const char *kRabbitmqMessageDeliveryTag = "rabbitmq.message.delivery_tag";

/**
  The name of the RabbitMQ virtual host that the messaging operation is scoped to.
  <p>
  RabbitMQ <a href="https://www.rabbitmq.com/docs/vhosts">virtual hosts</a> provide logical grouping
  and separation of resources (exchanges, queues, bindings) within a single broker or cluster.
 */
static constexpr const char *kRabbitmqVhostName = "rabbitmq.vhost.name";

}  // namespace rabbitmq
}  // namespace semconv
OPENTELEMETRY_END_NAMESPACE
