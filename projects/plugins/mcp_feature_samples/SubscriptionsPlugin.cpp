#include <memory>
#include <mutex>
#include <string>

#include <cppmcp/server.hpp>
#include <cppmcp/server/features.hpp>

#include <mcpsdk/McpPluginApi.hpp>

namespace {

constexpr const char* kStatusResourceUri = "demo://status";

struct DemoStatus {
    std::mutex mutex;
    std::string text = "The sample status is ready.";
};

}  // namespace

extern "C" MCPSDK_PLUGIN_API void
RegisterMcpProvidersV1(mcpsdk::McpProviderRegistry& registry) {
    auto status = std::make_shared<DemoStatus>();
    registry.resources().addProvider(
        "sample.status-resource", [status](cppmcp::Server& server) {
            server.resource(kStatusResourceUri)
                .name("Sample status")
                .description("A small mutable resource for demonstrating subscriptions.")
                .mime_type("text/plain")
                .handler([status](const cppmcp::examples::CallContext&) {
                    std::lock_guard lock(status->mutex);
                    return cppmcp::ReadResult{{{"contents", nlohmann::json::array({
                        {{"uri", kStatusResourceUri},
                         {"mimeType", "text/plain"},
                         {"text", status->text}}
                    })}}};
                });
        });

    registry.tools().addProvider(
        "sample.update-status", [status](cppmcp::Server& server) {
            cppmcp::ToolDefinition definition;
            definition.name = "sample_update_status";
            definition.title = "Update sample status";
            definition.description =
                "Update demo://status and notify clients subscribed to that resource.";
            definition.input_schema = {
                {"type", "object"},
                {"properties", {{"text", {{"type", "string"}, {"maxLength", 200}}}}},
                {"required", nlohmann::json::array({"text"})},
                {"additionalProperties", false}
            };
            cppmcp::ToolBuilder builder(std::move(definition));
            server.add_tool(std::move(builder),
                [&server, status](const nlohmann::json& arguments, const nlohmann::json&,
                                  cppmcp::ToolContext&) -> cppmcp::ToolHandlerResult {
                    const auto text = arguments.at("text").get<std::string>();
                    {
                        std::lock_guard lock(status->mutex);
                        status->text = text;
                    }
                    server.notify_resource_updated(kStatusResourceUri);
                    return cppmcp::ToolResult::text(
                        "Updated demo://status; subscribed clients were notified.");
                });
        });
}
