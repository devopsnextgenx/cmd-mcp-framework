#include <cppmcp/server.hpp>

#include <mcpsdk/McpPluginApi.hpp>

extern "C" MCPSDK_PLUGIN_API void
RegisterMcpProvidersV1(mcpsdk::McpProviderRegistry& registry) {
    registry.tools().addProvider("sample.confirm-action", [](cppmcp::Server& server) {
        cppmcp::ToolDefinition definition;
        definition.name = "sample_confirm_action";
        definition.title = "Sample confirmation";
        definition.description =
            "Ask the connected client to confirm a non-sensitive sample action.";
        definition.input_schema = {
            {"type", "object"},
            {"properties", {{"action", {{"type", "string"}, {"maxLength", 100}}}}},
            {"required", nlohmann::json::array({"action"})},
            {"additionalProperties", false}
        };
        definition.handler = [](const nlohmann::json& arguments, const nlohmann::json& params)
            -> cppmcp::ToolHandlerResult {
            const auto responses = params.value("inputResponses", nlohmann::json::object());
            const auto response = responses.find("confirm_action");
            if (response == responses.end()) {
                nlohmann::json requests = nlohmann::json::object();
                requests["confirm_action"] = {
                    {"method", "elicitation/create"},
                    {"params", {
                        {"mode", "form"},
                        {"message", "Do you want to proceed with this sample action?"},
                        {"requestedSchema", {
                            {"type", "object"},
                            {"properties", {{"confirm", {{"type", "boolean"}}}}},
                            {"required", nlohmann::json::array({"confirm"})}
                        }}
                    }}
                };
                return cppmcp::InputRequired{std::move(requests), nlohmann::json::object()};
            }

            const auto accepted = response->is_object() &&
                response->value("action", std::string{}) == "accept" &&
                response->value("content", nlohmann::json::object()).value("confirm", false);
            return cppmcp::ToolResult::text(
                accepted ? "Confirmed: " + arguments.at("action").get<std::string>()
                         : "Action declined or cancelled.");
        };
        server.add_tool(std::move(definition));
    });
}
