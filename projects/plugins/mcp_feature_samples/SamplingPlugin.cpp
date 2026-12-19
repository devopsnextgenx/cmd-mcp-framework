#include <cppmcp/server.hpp>
#include <cppmcp/server/features.hpp>

#include <mcpsdk/McpPluginApi.hpp>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif

extern "C" MCPSDK_PLUGIN_API void
RegisterMcpProvidersV1(mcpsdk::McpProviderRegistry& registry) {
    registry.tools().addProvider("sample.client-sampling", [](cppmcp::Server& server) {
        cppmcp::ToolDefinition definition;
        definition.name = "sample_client_sampling";
        definition.title = "Sample client sampling";
        definition.description = "Ask a compatible client to summarize supplied text.";
        definition.input_schema = {
            {"type", "object"},
            {"properties", {{"text", {{"type", "string"}, {"maxLength", 4000}}}}},
            {"required", nlohmann::json::array({"text"})},
            {"additionalProperties", false}
        };
        cppmcp::ToolBuilder builder(std::move(definition));
        server.add_tool(std::move(builder),
            [](const nlohmann::json& arguments, const nlohmann::json&,
               cppmcp::ToolContext& context) -> cppmcp::ToolHandlerResult {
                const auto response = context.create_message(cppmcp::SamplingRequest{{
                    {"messages", nlohmann::json::array({
                        {{"role", "user"},
                         {"content", {{"type", "text"}, {"text", arguments.at("text")}}}}
                    })},
                    {"maxTokens", 256}
                }});

                const auto& content = response.value.at("content");
                if (content.is_object() && content.value("type", std::string{}) == "text") {
                    return cppmcp::ToolResult::text(
                        content.at("text").get<std::string>());
                }
                if (content.is_array()) {
                    for (const auto& block : content) {
                        if (block.is_object() && block.value("type", std::string{}) == "text" &&
                            block.contains("text") && block["text"].is_string()) {
                            return cppmcp::ToolResult::text(block["text"].get<std::string>());
                        }
                    }
                }
                return cppmcp::ToolResult::error_text(
                    "The client sampling response did not contain text.");
            });
    });
}

#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
