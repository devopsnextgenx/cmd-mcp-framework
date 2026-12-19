#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "cmdsdk/CommandRegistry.hpp"
#include "mcpsdk/McpPluginApi.hpp"

class PluginLoader {
 public:
  ~PluginLoader();

  bool load(const std::filesystem::path& plugin_path, cmdsdk::CommandRegistry& registry, std::string& error);
  void registerMcpProviders(mcpsdk::McpProviderRegistry& registry) const;

 private:
  struct LoadedPlugin {
    std::filesystem::path path;
    void* handle;
    mcpsdk::RegisterMcpProvidersV1Fn register_mcp_providers;
  };

  std::vector<LoadedPlugin> loaded_plugins_;
};
