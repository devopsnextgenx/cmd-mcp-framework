#include <cppmcp/server.hpp>
#include <cppmcp/server/features.hpp>

#include <mcpsdk/McpPluginApi.hpp>

extern "C" MCPSDK_PLUGIN_API void
RegisterMcpProvidersV1(mcpsdk::McpProviderRegistry& registry) {
    registry.prompts().addProvider("sample.feature-catalog", [](cppmcp::Server& server) {
        server.prompt("sample_feature_catalog")
            .title("Feature catalog")
            .description("Create a prompt about one of the sample MCP features.")
            .argument("feature", "Feature", "MCP feature to describe", true,
                      cppmcp::examples::prefix_provider({
                          "completions", "elicitation", "prompts", "roots",
                          "sampling", "subscriptions", "tasks"
                      }))
            .handler([](const cppmcp::examples::CallContext&,
                        const nlohmann::json& arguments) {
                const auto feature = arguments.at("feature").get<std::string>();
                return cppmcp::PromptResult{{{"messages", nlohmann::json::array({
                    {{"role", "user"},
                     {"content", {{"type", "text"},
                                  {"text", "Explain the MCP " + feature + " feature."}}}}
                })}}};
            });
    });
}
