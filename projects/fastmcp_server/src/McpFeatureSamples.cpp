#include "McpFeatureSamples.hpp"

#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include <cppmcp/server.hpp>
#include <cppmcp/server/features.hpp>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif

namespace fastmcp
{
    namespace
    {
        using json = nlohmann::json;

        constexpr const char* kStatusResourceUri = "demo://status";

        struct DemoStatus
        {
            std::mutex mutex;
            std::string text = "The sample status is ready.";
        };
    }

    void registerMcpFeatureSamples(cppmcp::Server& server)
    {
        server.prompt("sample_greeting")
            .title("Sample greeting")
            .description("Create a greeting prompt with an autocomplete name.")
            .argument("name", "Name", "Name to greet", true,
                      cppmcp::examples::prefix_provider({"Ada", "Grace", "Linus"}))
            .handler([](const cppmcp::examples::CallContext&, const json& arguments)
            {
                const auto name = arguments.at("name").get<std::string>();
                return cppmcp::PromptResult{{{"messages", json::array({
                    {{"role", "user"},
                     {"content", {{"type", "text"}, {"text", "Hello " + name + "!"}}}}
                })}}};
            });

        cppmcp::ToolDefinition task_tool;
        task_tool.name = "sample_long_task";
        task_tool.title = "Sample long-running task";
        task_tool.description = "Run a short, cancellable report as an MCP task.";
        task_tool.input_schema = {
            {"type", "object"},
            {"properties", {{"steps", {{"type", "integer"}, {"minimum", 1}, {"maximum", 20}}}}},
            {"additionalProperties", false}
        };
        cppmcp::ToolBuilder task_builder(std::move(task_tool));
        task_builder.task_mode(cppmcp::ToolTaskMode::optional);
        server.add_tool(std::move(task_builder),
            [](const json& arguments, const json&, cppmcp::TaskContext& context)
                -> cppmcp::ToolHandlerResult
            {
                const auto steps = arguments.value("steps", 5);
                for (int step = 1; step <= steps; ++step)
                {
                    if (context.is_cancelled())
                        return cppmcp::ToolResult::error_text("Sample task cancelled.");
                    if (context.is_task())
                        context.update_status("Step " + std::to_string(step) + " of " +
                                              std::to_string(steps));
                    std::this_thread::sleep_for(std::chrono::milliseconds(25));
                }
                return cppmcp::ToolResult::text("Sample task completed.");
            });

        cppmcp::ToolDefinition elicitation_tool;
        elicitation_tool.name = "sample_confirm_action";
        elicitation_tool.title = "Sample confirmation";
        elicitation_tool.description =
            "Ask the connected client to confirm a non-sensitive sample action.";
        elicitation_tool.input_schema = {
            {"type", "object"},
            {"properties", {{"action", {{"type", "string"}, {"maxLength", 100}}}}},
            {"required", json::array({"action"})},
            {"additionalProperties", false}
        };
        elicitation_tool.handler = [](const json& arguments, const json& params)
            -> cppmcp::ToolHandlerResult
        {
            const auto responses = params.value("inputResponses", json::object());
            const auto response = responses.find("confirm_action");
            if (response == responses.end())
            {
                json requests = json::object();
                requests["confirm_action"] = {
                    {"method", "elicitation/create"},
                    {"params", {
                        {"mode", "form"},
                        {"message", "Do you want to proceed with this sample action?"},
                        {"requestedSchema", {
                            {"type", "object"},
                            {"properties", {{"confirm", {{"type", "boolean"}}}}},
                            {"required", json::array({"confirm"})}
                        }}
                    }}
                };
                return cppmcp::InputRequired{std::move(requests), json::object()};
            }

            const auto accepted = response->is_object() &&
                response->value("action", std::string{}) == "accept" &&
                response->value("content", json::object()).value("confirm", false);
            return cppmcp::ToolResult::text(
                accepted ? "Confirmed: " + arguments.at("action").get<std::string>()
                         : "Action declined or cancelled.");
        };
        server.add_tool(std::move(elicitation_tool));

        cppmcp::ToolDefinition sampling_tool;
        sampling_tool.name = "sample_client_sampling";
        sampling_tool.title = "Sample client sampling";
        sampling_tool.description =
            "Ask a compatible client to summarize supplied text (legacy compatibility API).";
        sampling_tool.input_schema = {
            {"type", "object"},
            {"properties", {{"text", {{"type", "string"}, {"maxLength", 4000}}}}},
            {"required", json::array({"text"})},
            {"additionalProperties", false}
        };
        server.add_tool(std::move(sampling_tool),
            [](const json& arguments, const json&, cppmcp::ToolContext& context)
                -> cppmcp::ToolHandlerResult
            {
                const auto response = context.create_message(cppmcp::SamplingRequest{{
                    {"messages", json::array({
                        {{"role", "user"},
                         {"content", {{"type", "text"}, {"text", arguments.at("text")}}}}
                    })},
                    {"maxTokens", 256}
                }});
                const auto& content = response.value.at("content");
                if (content.is_object() && content.value("type", std::string{}) == "text")
                    return cppmcp::ToolResult::text(content.at("text").get<std::string>());
                if (content.is_array())
                {
                    for (const auto& block : content)
                    {
                        if (block.is_object() &&
                            block.value("type", std::string{}) == "text" &&
                            block.contains("text") && block["text"].is_string())
                            return cppmcp::ToolResult::text(block["text"].get<std::string>());
                    }
                }
                return cppmcp::ToolResult::error_text(
                    "The client sampling response did not contain text.");
            });

        cppmcp::ToolDefinition roots_tool;
        roots_tool.name = "sample_client_roots";
        roots_tool.title = "Sample client roots";
        roots_tool.description =
            "List roots shared by a compatible client (legacy compatibility API).";
        roots_tool.input_schema = {{"type", "object"}, {"additionalProperties", false}};
        server.add_tool(std::move(roots_tool),
            [](const json&, const json&, cppmcp::ToolContext& context)
            {
                json roots = json::array();
                for (const auto& root : context.list_roots())
                    roots.push_back({
                        {"uri", root.uri},
                        {"name", root.name ? json(*root.name) : json(nullptr)}
                    });
                return cppmcp::ToolResult::structured({{"roots", std::move(roots)}});
            });

        auto status = std::make_shared<DemoStatus>();
        server.resource(kStatusResourceUri)
            .name("Sample status")
            .description("A small mutable resource for demonstrating subscriptions.")
            .mime_type("text/plain")
            .handler([status](const cppmcp::examples::CallContext&)
            {
                std::lock_guard lock(status->mutex);
                return cppmcp::ReadResult{{{"contents", json::array({
                    {{"uri", kStatusResourceUri},
                     {"mimeType", "text/plain"},
                     {"text", status->text}}
                })}}};
            });

        cppmcp::ToolDefinition update_status_tool;
        update_status_tool.name = "sample_update_status";
        update_status_tool.title = "Update sample status";
        update_status_tool.description =
            "Update demo://status and notify clients subscribed to that resource.";
        update_status_tool.input_schema = {
            {"type", "object"},
            {"properties", {{"text", {{"type", "string"}, {"maxLength", 200}}}}},
            {"required", json::array({"text"})},
            {"additionalProperties", false}
        };
        server.add_tool(std::move(update_status_tool),
            [&server, status](const json& arguments, const json&, cppmcp::ToolContext&)
                -> cppmcp::ToolHandlerResult
            {
                const auto text = arguments.at("text").get<std::string>();
                {
                    std::lock_guard lock(status->mutex);
                    status->text = text;
                }
                server.notify_resource_updated(kStatusResourceUri);
                return cppmcp::ToolResult::text(
                    "Updated demo://status; subscribed clients were notified.");
            });
    }
}

#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
