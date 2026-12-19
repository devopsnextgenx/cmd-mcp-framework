#include <cppmcp/server.hpp>

#include <mcpsdk/McpPluginApi.hpp>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif

extern "C" MCPSDK_PLUGIN_API void
RegisterMcpProvidersV1(mcpsdk::McpProviderRegistry& registry) {
    registry.tools().addProvider("sample.client-roots", [](cppmcp::Server& server) {
        cppmcp::ToolDefinition definition;
        definition.name = "sample_client_roots";
        definition.title = "Sample client roots";
        definition.description = "List roots shared by a compatible client.";
        definition.input_schema = {
            {"type", "object"},
            {"additionalProperties", false}
        };
        cppmcp::ToolBuilder builder(std::move(definition));
        server.add_tool(std::move(builder),
            [](const nlohmann::json&, const nlohmann::json&,
               cppmcp::ToolContext& context) -> cppmcp::ToolHandlerResult {
                nlohmann::json roots = nlohmann::json::array();
                for (const auto& root : context.list_roots()) {
                    roots.push_back({
                        {"uri", root.uri},
                        {"name", root.name ? nlohmann::json(*root.name) : nlohmann::json(nullptr)}
                    });
                }
                return cppmcp::ToolResult::structured({{"roots", std::move(roots)}});
            });
    });
}

#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
