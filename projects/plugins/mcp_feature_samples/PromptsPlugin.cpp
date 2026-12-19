#include <cppmcp/server.hpp>
#include <cppmcp/server/features.hpp>

#include <mcpsdk/McpPluginApi.hpp>

extern "C" MCPSDK_PLUGIN_API void
RegisterMcpProvidersV1(mcpsdk::McpProviderRegistry& registry) {
    registry.prompts().addProvider("sample.greeting", [](cppmcp::Server& server) {
        server.prompt("sample_greeting")
            .title("Sample greeting")
            .description("Create a greeting prompt with a name completion provider.")
            .argument("name", "Name", "Name to greet", true,
                      cppmcp::examples::prefix_provider({"Ada", "Grace", "Linus"}))
            .handler([](const cppmcp::examples::CallContext&,
                        const nlohmann::json& arguments) {
                const auto name = arguments.at("name").get<std::string>();
                return cppmcp::PromptResult{{{"messages", nlohmann::json::array({
                    {{"role", "user"},
                     {"content", {{"type", "text"}, {"text", "Hello " + name + "!"}}}}
                })}}};
            });
    });
}
