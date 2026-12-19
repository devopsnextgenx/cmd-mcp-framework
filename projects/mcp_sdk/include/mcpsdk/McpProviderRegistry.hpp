#pragma once

#include <functional>
#include <string>
#include <vector>

#include <cppmcp/server.hpp>

#if defined(_WIN32)
#if defined(MCPSDK_BUILDING_LIBRARY)
#define MCPSDK_API __declspec(dllexport)
#else
#define MCPSDK_API __declspec(dllimport)
#endif
#define MCPSDK_PLUGIN_API __declspec(dllexport)
#else
#define MCPSDK_API __attribute__((visibility("default")))
#define MCPSDK_PLUGIN_API __attribute__((visibility("default")))
#endif

namespace mcpsdk {

class MCPSDK_API ProviderCategoryRegistry {
 public:
  using Registration = std::function<void(cppmcp::Server&)>;

  void addProvider(std::string provider_id, Registration registration);
  void registerProviders(cppmcp::Server& server) const;

 private:
  struct Entry {
    std::string provider_id;
    Registration registration;
  };

  std::vector<Entry> providers_;
};

class MCPSDK_API PromptProviderRegistry final : public ProviderCategoryRegistry {};
class MCPSDK_API ToolProviderRegistry final : public ProviderCategoryRegistry {};
class MCPSDK_API ResourceProviderRegistry final : public ProviderCategoryRegistry {};

class MCPSDK_API McpProviderRegistry {
 public:
  PromptProviderRegistry& prompts() noexcept;
  ToolProviderRegistry& tools() noexcept;
  ResourceProviderRegistry& resources() noexcept;

  void registerProviders(cppmcp::Server& server) const;

 private:
  PromptProviderRegistry prompts_;
  ToolProviderRegistry tools_;
  ResourceProviderRegistry resources_;
};

}  // namespace mcpsdk
