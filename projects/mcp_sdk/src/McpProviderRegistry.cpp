#include "mcpsdk/McpProviderRegistry.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace mcpsdk {

void ProviderCategoryRegistry::addProvider(std::string provider_id,
                                           Registration registration) {
  if (provider_id.empty()) {
    throw std::invalid_argument("MCP provider id cannot be empty");
  }
  if (!registration) {
    throw std::invalid_argument("MCP provider registration callback cannot be empty");
  }
  const auto duplicate = std::find_if(
      providers_.begin(), providers_.end(),
      [&provider_id](const Entry& entry) { return entry.provider_id == provider_id; });
  if (duplicate != providers_.end()) {
    throw std::invalid_argument("Duplicate MCP provider id: " + provider_id);
  }

  providers_.push_back({std::move(provider_id), std::move(registration)});
}

void ProviderCategoryRegistry::registerProviders(cppmcp::Server& server) const {
  for (const auto& provider : providers_) {
    try {
      provider.registration(server);
    } catch (const std::exception& exception) {
      throw std::runtime_error(
          "MCP provider '" + provider.provider_id +
          "' registration failed: " + exception.what());
    } catch (...) {
      throw std::runtime_error(
          "MCP provider '" + provider.provider_id +
          "' registration failed with a non-standard exception");
    }
  }
}

PromptProviderRegistry& McpProviderRegistry::prompts() noexcept {
  return prompts_;
}

ToolProviderRegistry& McpProviderRegistry::tools() noexcept {
  return tools_;
}

ResourceProviderRegistry& McpProviderRegistry::resources() noexcept {
  return resources_;
}

void McpProviderRegistry::registerProviders(cppmcp::Server& server) const {
  prompts_.registerProviders(server);
  tools_.registerProviders(server);
  resources_.registerProviders(server);
}

}  // namespace mcpsdk
