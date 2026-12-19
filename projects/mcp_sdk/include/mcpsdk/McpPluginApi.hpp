#pragma once

#include <cstdint>

#include "mcpsdk/McpProviderRegistry.hpp"

namespace mcpsdk {

inline constexpr std::uint32_t kMcpPluginAbiVersion = 1;
inline constexpr char kRegisterMcpProvidersV1Symbol[] = "RegisterMcpProvidersV1";

using RegisterMcpProvidersV1Fn = void (*)(McpProviderRegistry&);

}  // namespace mcpsdk
