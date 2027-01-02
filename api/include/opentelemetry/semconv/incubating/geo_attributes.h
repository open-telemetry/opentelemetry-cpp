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
namespace geo
{

/**
  Two-letter code representing continent’s name.
 */
static constexpr const char *kGeoContinentCode = "geo.continent.code";

/**
  Two-letter ISO Country Code (<a href="https://wikipedia.org/wiki/ISO_3166-1#Codes">ISO 3166-1
  alpha2</a>).
 */
static constexpr const char *kGeoCountryIsoCode = "geo.country.iso_code";

/**
  The identifier assigned by the <a href="https://www.geonames.org/">GeoNames</a> database to the
  geographic feature associated with the location. <p> The value is the integer record identifier
  from the <a href="https://download.geonames.org/export/dump/readme.txt">GeoNames database</a>. If
  the identifier is unknown, the attribute SHOULD NOT be set. The identifier describes a geographic
  feature, such as a city, region, or country, and does not establish the exact physical location of
  a device or IP address.
 */
static constexpr const char *kGeoGeonameId = "geo.geoname.id";

/**
  Locality name. Represents the name of a city, town, village, or similar populated place.
 */
static constexpr const char *kGeoLocalityName = "geo.locality.name";

/**
  Latitude of the geo location in <a
  href="https://wikipedia.org/wiki/World_Geodetic_System#WGS84">WGS84</a>.
 */
static constexpr const char *kGeoLocationLat = "geo.location.lat";

/**
  Longitude of the geo location in <a
  href="https://wikipedia.org/wiki/World_Geodetic_System#WGS84">WGS84</a>.
 */
static constexpr const char *kGeoLocationLon = "geo.location.lon";

/**
  Postal code associated with the location. Values appropriate for this field may also be known as a
  postcode or ZIP code and will vary widely from country to country.
 */
static constexpr const char *kGeoPostalCode = "geo.postal_code";

/**
  Region ISO code (<a href="https://wikipedia.org/wiki/ISO_3166-2">ISO 3166-2</a>).
 */
static constexpr const char *kGeoRegionIsoCode = "geo.region.iso_code";

namespace GeoContinentCodeValues
{
/**
  Africa
 */
static constexpr const char *kAf = "AF";

/**
  Antarctica
 */
static constexpr const char *kAn = "AN";

/**
  Asia
 */
static constexpr const char *kAs = "AS";

/**
  Europe
 */
static constexpr const char *kEu = "EU";

/**
  North America
 */
static constexpr const char *kNa = "NA";

/**
  Oceania
 */
static constexpr const char *kOc = "OC";

/**
  South America
 */
static constexpr const char *kSa = "SA";

}  // namespace GeoContinentCodeValues

}  // namespace geo
}  // namespace semconv
OPENTELEMETRY_END_NAMESPACE
