#include <chrono>
#include <string>
#include <thread>

#include <cppmcp/server.hpp>
#include <cppmcp/server/features.hpp>

#include <mcpsdk/McpPluginApi.hpp>

extern "C" MCPSDK_PLUGIN_API void
RegisterMcpProvidersV1(mcpsdk::McpProviderRegistry& registry) {
    registry.tools().addProvider("sample.long-task", [](cppmcp::Server& server) {
        cppmcp::ToolDefinition definition;
        definition.name = "sample_long_task";
        definition.title = "Sample long-running task";
        definition.description = "Run a short, cancellable report as an MCP task.";
        definition.input_schema = {
            {"type", "object"},
            {"properties", {{"steps", {{"type", "integer"}, {"minimum", 1}, {"maximum", 20}}}}},
            {"additionalProperties", false}
        };

        cppmcp::ToolBuilder builder(std::move(definition));
        builder.task_mode(cppmcp::ToolTaskMode::optional);
        server.add_tool(std::move(builder),
            [](const nlohmann::json& arguments, const nlohmann::json&,
               cppmcp::TaskContext& context) -> cppmcp::ToolHandlerResult {
                const auto steps = arguments.value("steps", 5);
                for (int step = 1; step <= steps; ++step) {
                    if (context.is_cancelled()) {
                        return cppmcp::ToolResult::error_text("Sample task cancelled.");
                    }
                    if (context.is_task()) {
                        context.update_status("Step " + std::to_string(step) + " of " +
                                              std::to_string(steps));
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(25));
                }
                return cppmcp::ToolResult::text("Sample task completed.");
            });
    });
}
