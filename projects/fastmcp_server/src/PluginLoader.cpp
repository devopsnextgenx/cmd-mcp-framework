#include "PluginLoader.hpp"

#include <filesystem>

#include "cmdsdk/PluginApi.hpp"
#include "mcpsdk/McpPluginApi.hpp"

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {

template <typename Function>
Function resolvePluginSymbol(void* module,
                             const std::filesystem::path& plugin_path,
                             const char* symbol_name,
                             bool& inherited_symbol) {
#if defined(_WIN32)
  return reinterpret_cast<Function>(
      GetProcAddress(reinterpret_cast<HMODULE>(module), symbol_name));
#else
  dlerror();
  auto* address = dlsym(module, symbol_name);
  if (dlerror() != nullptr || address == nullptr) {
    return nullptr;
  }

  Dl_info symbol_info{};
  std::error_code path_error;
  if (dladdr(address, &symbol_info) == 0 || symbol_info.dli_fname == nullptr ||
      !std::filesystem::equivalent(plugin_path, symbol_info.dli_fname, path_error) ||
      path_error) {
    inherited_symbol = true;
    return nullptr;
  }

  return reinterpret_cast<Function>(address);
#endif
}

void closeHandle(void* handle) {
  if (handle == nullptr) {
    return;
  }

#if defined(_WIN32)
  FreeLibrary(reinterpret_cast<HMODULE>(handle));
#else
  dlclose(handle);
#endif
}

}  // namespace

PluginLoader::~PluginLoader() {
  for (auto& plugin : loaded_plugins_) {
    closeHandle(plugin.handle);
    plugin.handle = nullptr;
  }
}

bool PluginLoader::load(const std::filesystem::path& plugin_path, cmdsdk::CommandRegistry& registry, std::string& error) {
  if (!std::filesystem::exists(plugin_path)) {
    error = "Plugin not found: " + plugin_path.string();
    return false;
  }

#if defined(_WIN32)
  const auto plugin_path_string = plugin_path.string();
  auto* module = LoadLibraryA(plugin_path_string.c_str());
  if (module == nullptr) {
    error = "Failed to load plugin: " + plugin_path_string;
    return false;
  }

#else
  auto* module = dlopen(plugin_path.c_str(), RTLD_NOW);
  if (module == nullptr) {
    const auto* dl_error = dlerror();
    error = "Failed to load plugin: " + plugin_path.string() +
            (dl_error != nullptr ? (" (" + std::string(dl_error) + ")") : std::string());
    return false;
  }

#endif

  bool inherited_symbol = false;
  auto register_commands = resolvePluginSymbol<cmdsdk::RegisterCommandsFn>(
      module, plugin_path, "RegisterCommands", inherited_symbol);
  auto register_mcp_providers =
      resolvePluginSymbol<mcpsdk::RegisterMcpProvidersV1Fn>(
          module, plugin_path, mcpsdk::kRegisterMcpProvidersV1Symbol,
          inherited_symbol);
  if (register_commands == nullptr && register_mcp_providers == nullptr) {
    error = inherited_symbol
        ? "Plugin entry points must be defined by the plugin itself: " +
              plugin_path.string()
        : "No RegisterCommands or RegisterMcpProvidersV1 symbol found in plugin: " +
              plugin_path.string();
    closeHandle(module);
    return false;
  }

  try {
    if (register_commands != nullptr) {
      register_commands(registry);
    }
  } catch (const std::exception& exception) {
    error = "Plugin registration failed for " + plugin_path.string() + ": " +
            exception.what();
    closeHandle(module);
    return false;
  } catch (...) {
    error = "Plugin registration failed for " + plugin_path.string() +
            " with a non-standard exception";
    closeHandle(module);
    return false;
  }

  loaded_plugins_.push_back({plugin_path, module, register_mcp_providers});
  return true;
}

void PluginLoader::registerMcpProviders(mcpsdk::McpProviderRegistry& registry) const {
  for (const auto& plugin : loaded_plugins_) {
    if (plugin.register_mcp_providers != nullptr) {
      try {
        plugin.register_mcp_providers(registry);
      } catch (const std::exception& exception) {
        throw std::runtime_error(
            "MCP provider registration failed for " + plugin.path.string() +
            ": " + exception.what());
      } catch (...) {
        throw std::runtime_error(
            "MCP provider registration failed for " + plugin.path.string() +
            " with a non-standard exception");
      }
    }
  }
}
