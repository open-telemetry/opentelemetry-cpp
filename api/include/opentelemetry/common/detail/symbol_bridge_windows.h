// Copyright The OpenTelemetry Authors
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "opentelemetry/version.h"

#ifndef OPENTELEMETRY_SYMBOL_BRIDGE_NOINLINE
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <Windows.h>
#endif

OPENTELEMETRY_BEGIN_NAMESPACE
namespace common
{
namespace detail
{

void *LoadSymbolBridgeSymbol(const char *symbol_name) noexcept;

template <typename Signature, typename Disambiguate = void>
Signature LoadSymbolBridgeSymbol(const char *symbol_name) noexcept
{
  static const auto symbol = LoadSymbolBridgeSymbol(symbol_name);
  return reinterpret_cast<Signature>(symbol);
}

#ifndef OPENTELEMETRY_SYMBOL_BRIDGE_NOINLINE
inline
#endif

#if !defined(OPENTELEMETRY_SYMBOL_BRIDGE_NOINLINE) || defined(OPENTELEMETRY_SYMBOL_BRIDGE_IMPL)
    void *
    LoadSymbolBridgeSymbol(const char *symbol_name) noexcept
{
  struct ModuleLifetime
  {
    ::HMODULE module{nullptr};
    
    ModuleLifetime()
    {
      ::GetModuleHandleExW(0x0, L"opentelemetry_api_symbol_bridge", &module);
    }
    ~ModuleLifetime()
    {
      if (module)
      {
        ::FreeLibrary(module);
      }
    }
  };

  static const ModuleLifetime bridge_module;
  if (!bridge_module.module)
    return nullptr;

  const auto address = ::GetProcAddress(bridge_module.module, symbol_name);
  return reinterpret_cast<void *>(address);
}
#endif

}  // namespace detail
}  // namespace common
OPENTELEMETRY_END_NAMESPACE
