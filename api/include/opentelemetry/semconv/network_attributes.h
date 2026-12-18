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
namespace network
{

/**
  Local address of the network connection - IP address or UNIX domain socket name.
 */
static constexpr const char *kNetworkLocalAddress = "network.local.address";

/**
  Local port number of the network connection.
 */
static constexpr const char *kNetworkLocalPort = "network.local.port";

/**
  Peer address of the network connection - IP address or UNIX domain socket name.
 */
static constexpr const char *kNetworkPeerAddress = "network.peer.address";

/**
  Peer port number of the network connection.
 */
static constexpr const char *kNetworkPeerPort = "network.peer.port";

/**
  <a href="https://wikipedia.org/wiki/Application_layer">OSI application layer</a> or non-OSI
  equivalent. <p> The value SHOULD be normalized to lowercase.
 */
static constexpr const char *kNetworkProtocolName = "network.protocol.name";

/**
  The actual version of the protocol used for network communication.
  <p>
  If protocol version is subject to negotiation (for example using <a
  href="https://www.rfc-editor.org/rfc/rfc7301.html">ALPN</a>), this attribute SHOULD be set to the
  negotiated version. If the actual protocol version is not known, this attribute SHOULD NOT be set.
 */
static constexpr const char *kNetworkProtocolVersion = "network.protocol.version";

/**
  <a href="https://wikipedia.org/wiki/Transport_layer">OSI transport layer</a>, <a
  href="https://www.iana.org/assignments/protocol-numbers">IANA protocol number</a> keyword for IP
  packets, or <a href="https://wikipedia.org/wiki/Inter-process_communication">inter-process
  communication method</a>. <p> The value SHOULD be normalized to lowercase. <p> For IP packets,
  well-known values are IANA protocol-number keywords, lowercased
  (<a href="https://www.iana.org/assignments/protocol-numbers">Assigned Internet Protocol
  Numbers</a>) from the IPv4 @code Protocol @endcode or IPv6 @code Next Header @endcode field. @code
  ipv4 @endcode and
  @code ipv6 @endcode mean IP-in-IP encapsulation, not @code network.type @endcode. @code pipe
  @endcode,
  @code unix @endcode, and @code quic @endcode are not IANA protocol numbers.
  <p>
  Consider always setting the transport when setting a port number, since
  a port number is ambiguous without knowing the transport. For example
  different processes could be listening on TCP port 12345 and UDP port 12345.
  <p>
  If the instrumentation unwraps IP-in-IP, GRE, or ESP, it SHOULD set
  @code network.transport @endcode to the inner protocol. Otherwise it MAY emit
  @code ipv4 @endcode, @code ipv6 @endcode, @code gre @endcode, or @code esp @endcode.
 */
static constexpr const char *kNetworkTransport = "network.transport";

/**
  <a href="https://wikipedia.org/wiki/EtherType">EtherType</a> of the observed frame, or <a
  href="https://wikipedia.org/wiki/Network_layer">OSI network layer</a> / non-OSI equivalent for
  non-Ethernet networks. <p> The value SHOULD be normalized to lowercase. <p> Well-known values are
  IEEE 802 EtherTypes. See <a
  href="https://www.iana.org/assignments/ieee-802-numbers#ieee-802-numbers-1">IANA IEEE 802
  Numbers</a>. An EtherType may name an L2 encapsulation (@code vlan @endcode) or an L3 payload
  (@code ipv4 @endcode).
  <p>
  If the instrumentation unwraps L2 encapsulations (@code vlan @endcode, @code qinq @endcode,
  @code macsec @endcode, @code pbb @endcode), it SHOULD set @code network.type @endcode to the inner
  EtherType. Otherwise it MAY emit the encapsulation type. <p>
  @code ipv4 @endcode and @code ipv6 @endcode here are EtherTypes, not IANA protocol numbers.
 */
static constexpr const char *kNetworkType = "network.type";

namespace NetworkTransportValues
{
/**
  TCP (IANA protocol 6)
 */
static constexpr const char *kTcp = "tcp";

/**
  UDP (IANA protocol 17)
 */
static constexpr const char *kUdp = "udp";

/**
  Named or anonymous pipe. Not IANA protocol 131 (Private IP Encapsulation within IP).
 */
static constexpr const char *kPipe = "pipe";

/**
  UNIX domain socket
 */
static constexpr const char *kUnix = "unix";

/**
  QUIC transport protocol. Not an IANA protocol number; QUIC typically runs over UDP.
 */
static constexpr const char *kQuic = "quic";

}  // namespace NetworkTransportValues

namespace NetworkTypeValues
{
/**
  IPv4 (EtherType 0x0800)
 */
static constexpr const char *kIpv4 = "ipv4";

/**
  IPv6 (EtherType 0x86DD)
 */
static constexpr const char *kIpv6 = "ipv6";

}  // namespace NetworkTypeValues

}  // namespace network
}  // namespace semconv
OPENTELEMETRY_END_NAMESPACE
