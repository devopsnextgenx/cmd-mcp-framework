// ---------------------------------------------------------------------------
// fastmcp_server/src/main.cpp
//
// MCP protocol layer  → cppmcp (devopsnextgenx/nextgenx-mcp-sdk, C++20)
//   Server, tool/resource registration, and Streamable HTTP transport use cppmcp.
//
// Auxiliary REST layer and plugin registration are in their own TUs:
//   RestImplementation.cpp  — httplib routes, Swagger, CORS, homepage
//   PluginRegistration.cpp  — plugin discovery, tool/resource registration
//
// Port layout:
//   MCP  → port N   (e.g. 5432) — cppmcp Streamable HTTP transport
//   REST → port N+1 (e.g. 5433) — httplib on a detached thread
// ---------------------------------------------------------------------------

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <csignal>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

// ── cppmcp SDK ────────────────────────────────────────────────────────────
#include <cppmcp/core/connection.hpp>
#include <cppmcp/server.hpp>
#include <cppmcp/server/features.hpp>
#include <cppmcp/transport/http.hpp>
#include <cppmcp/transport/stdio.hpp>

// ── Auxiliary HTTP ────────────────────────────────────────────────────────
#include <httplib.h>
#include <nlohmann/json.hpp>

#include "FastMcpStringUtils.hpp"
#include "PluginLoader.hpp"
#include "PluginRegistration.hpp"
#include "FastMcpLogger.hpp"
#include "RestImplementation.hpp"
#include "cmdsdk/CommandRegistry.hpp"
#include "cmdsdk/OpenApiAggregator.hpp"

// ===========================================================================
// Global state (referenced by PluginRegistration.cpp via extern)
// ===========================================================================

std::atomic_bool     gStopRequested{ false };
std::atomic_bool     gMcpDebug{ false };
std::atomic_uint64_t gMcpServerInstanceCounter{ 0 };
std::mutex           gLogMutex;

namespace
{

using json        = nlohmann::json;
using StringUtils = fastmcp::FastMcpStringUtils;

constexpr int kDefaultServerPort = CMDSDK_SERVER_PORT;

using ProtocolMode = fastmcp::ProtocolMode;

enum class TransportMode { HTTP, STDIO };

struct ServerConfig
{
    int                              port          = kDefaultServerPort;
    std::vector<std::filesystem::path> plugin_paths;
    ProtocolMode                     protocol_mode = ProtocolMode::ALL;
    TransportMode                    transport_mode = TransportMode::HTTP;
};

// ── Logging (also called from PluginRegistration.cpp via extern) ──────────

} // anonymous namespace

namespace
{

std::string currentExceptionMessage()
{
    try { throw; }
    catch (const std::exception& ex) { return ex.what(); }
    catch (...)                       { return "non-std exception"; }
}

bool envFlagEnabled(const char* name, bool default_value = false)
{
    const char* value = std::getenv(name);
    if (!value) return default_value;
    std::string v = value;
    std::transform(v.begin(), v.end(), v.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return !(v == "0" || v == "false" || v == "off" || v == "no");
}

void handleSignal(int) { gStopRequested.store(true); }

// ── Argument parsing ──────────────────────────────────────────────────────

ServerConfig parseArguments(int argc, char** argv)
{
    ServerConfig cfg;
    for (int i = 1; i < argc; ++i)
    {
        std::string arg = argv[i];
        if (StringUtils::beginsWith(arg, "--port="))
        {
            cfg.port = std::stoi(arg.substr(7));
        }
        else if (StringUtils::beginsWith(arg, "--plugins="))
        {
            std::stringstream ss(arg.substr(10));
            std::string p;
            while (std::getline(ss, p, ','))
                if (!p.empty()) cfg.plugin_paths.emplace_back(p);
        }
        else if (StringUtils::beginsWith(arg, "--protocol="))
        {
            std::string m = arg.substr(11);
            if      (m == "mcp")  cfg.protocol_mode = ProtocolMode::MCP_ONLY;
            else if (m == "rest") cfg.protocol_mode = ProtocolMode::REST_ONLY;
            else if (m == "all")  cfg.protocol_mode = ProtocolMode::ALL;
            else { std::cerr << "Invalid protocol: " << m << '\n'; exit(1); }
        }
        else if (StringUtils::beginsWith(arg, "--transport="))
        {
            std::string m = arg.substr(12);
            if      (m == "http")  cfg.transport_mode = TransportMode::HTTP;
            else if (m == "stdio") cfg.transport_mode = TransportMode::STDIO;
            else { std::cerr << "Invalid transport: " << m << '\n'; exit(1); }
        }
        else
        {
            std::cerr << "Unknown argument: " << arg << '\n'
                      << "Usage: " << argv[0]
                      << " [--transport=http|stdio] [--port=PORT] [--plugins=P1,P2,...]"
                         " [--protocol=mcp|rest|all]\n";
            exit(1);
        }
    }
    return cfg;
}

// ── RuntimeResource (kept in main; only MCP resource registration uses it) ─

struct RuntimeResource
{
    std::string uri;
    std::string name;
    std::string description;
    std::string mime_type;
    std::function<std::string()> body_provider;
};

bool addRuntimeResource(std::vector<RuntimeResource>& resources,
                        std::set<std::string>& seen_resource_uris,
                        RuntimeResource resource,
                        bool mcp_debug)
{
    if (!seen_resource_uris.insert(resource.uri).second)
    {
        if (mcp_debug)
            fastmcp::logDiag("MCP-RESOURCE", "Skipping duplicate resource URI " + resource.uri);
        return false;
    }
    resources.push_back(std::move(resource));
    return true;
}

void runStdioServer(cppmcp::Server& server)
{
    auto transport = std::make_shared<cppmcp::transport::StdioServerTransport>();
    transport->set_stdout_guard(true);
    auto connection = std::make_shared<cppmcp::core::Connection>(transport);

    connection->set_request_handler([&server, transport](const cppmcp::core::Request& request)
    {
        auto response = server.handle_message(request);
        if (std::holds_alternative<cppmcp::core::ResultResponse>(response) ||
            std::holds_alternative<cppmcp::core::ErrorResponse>(response))
            transport->send(response);
    });
    connection->set_notification_handler([&server](const cppmcp::core::Notification& notification)
    {
        (void)server.handle_notification(notification);
    });

    std::mutex done_mutex;
    std::condition_variable done_cv;
    bool done = false;
    transport->on_close([&](cppmcp::core::CloseReason)
    {
        {
            std::lock_guard<std::mutex> lock(done_mutex);
            done = true;
        }
        done_cv.notify_one();
    });

    connection->start();
    {
        std::unique_lock<std::mutex> lock(done_mutex);
        done_cv.wait(lock, [&done] { return done; });
    }
    connection->close();
}

// ── MCP server factory ─────────────────────────────────────────────────────

std::unique_ptr<cppmcp::Server>
createConfiguredMcpServer(const cmdsdk::CommandRegistry& registry,
                          const std::vector<RuntimeResource>& resources,
                          PluginLoader& plugin_loader)
{
    const auto server_instance_id = ++gMcpServerInstanceCounter;
    const bool mcp_debug          = gMcpDebug.load();

    if (mcp_debug)
        fastmcp::logDiag("MCP-CONNECT",
            "Creating MCP server instance #" + std::to_string(server_instance_id) +
            " (server startup)");

    try
    {
        auto mcp_server = std::make_unique<cppmcp::Server>(
            cppmcp::ServerInfo{"cmd-mcp-server", "cmd-mcp-server", "0.3.0"});

        // ── Register tools ─────────────────────────────────────────────────
        fastmcp::ToolRegistrationState registration_state;

        for (const auto& meta : registry.listMetadata())
        {
            const auto cmd_name = meta.cmd_name;

            const auto cmd_handler = [&registry, cmd_name](const json& args) -> json
            {
                auto command = registry.create(cmd_name);
                if (!command)
                    throw std::runtime_error("Tool not found: " + cmd_name);
                std::string error;
                if (!command->validate(args, error))
                    throw std::invalid_argument("Validation failed: " + error);
                if (!command->execute(args, error))
                    throw std::runtime_error("Execution failed: " + error);
                return command->getResult();
            };

            if (meta.is_tool)
                fastmcp::registerCmdAsTool(registry, *mcp_server, meta,
                                           cmd_handler, registration_state);

            if (meta.is_app_tool)
                fastmcp::registerAppToolWithUI(registry, *mcp_server, meta,
                                               registration_state);
        }

        // ── Register resources ─────────────────────────────────────────────
        for (const auto& resource : resources)
        {
            cppmcp::examples::ResourceDefinition definition;
            definition.uri         = resource.uri;
            definition.name        = resource.name;
            definition.description = resource.description;
            definition.mime_type   = resource.mime_type;
            definition.read        = [resource, mcp_debug]()
            {
                if (mcp_debug)
                    fastmcp::logDiag("MCP-RESOURCE-READ", "uri=" + resource.uri);
                cppmcp::examples::ResourceContent content;
                content.text = resource.body_provider();
                content.mime_type = resource.mime_type + ";profile=mcp-app";
                return content;
            };

            if (mcp_debug)
                fastmcp::logDiag("MCP-REGISTER", "Registering resource " + resource.uri);

            mcp_server->features().add_resource(std::move(definition));
        }

        mcpsdk::McpProviderRegistry mcp_provider_registry;
        plugin_loader.registerMcpProviders(mcp_provider_registry);
        mcp_provider_registry.registerProviders(*mcp_server);

        return mcp_server;
    }
    catch (...)
    {
        fastmcp::logDiag("MCP-CONNECT",
            "Failed to construct MCP server instance #" + std::to_string(server_instance_id) +
            ": " + currentExceptionMessage());
        throw;
    }
}

} // anonymous namespace

// ===========================================================================
// main
// ===========================================================================
int main(int argc, char** argv)
{
    ServerConfig config = parseArguments(argc, argv);
    if (config.transport_mode == TransportMode::STDIO)
        std::cout.rdbuf(std::cerr.rdbuf());

    gMcpDebug.store(envFlagEnabled("FASTMCP_MCP_DEBUG", false));
    const bool mcp_debug          = gMcpDebug.load();

    if (config.plugin_paths.empty())
        config.plugin_paths = fastmcp::getAllPluginsInLib(argv[0]);

    // ── Load plugins ───────────────────────────────────────────────────────
    // Keep plugin code loaded through destruction of SDK static provider registrars.
    static PluginLoader        loader;
    cmdsdk::CommandRegistry    registry;
    cmdsdk::OpenApiAggregator  api_aggregator;
    bool                       loaded_at_least_one = false;

    for (const auto& path : config.plugin_paths)
    {
        std::string err;
        if (loader.load(path, registry, err))
        {
            loaded_at_least_one = true;
            std::cout << "Loaded plugin: " << path << '\n';
        }
        else
        {
            std::cerr << "Failed to load: " << path << ": " << err << '\n';
        }
    }

    if (config.transport_mode == TransportMode::HTTP)
        fastmcp::buildOpenApiAggregator(registry, api_aggregator);

    if (!loaded_at_least_one)
        std::cerr << "Warning: no plugins loaded.\n";

    // ── Build MCP resources (external mcp-apps + app-tool metadata) ─────
    std::vector<RuntimeResource> resources;
    std::set<std::string>        seen_resource_uris;

    for (const auto& meta : registry.listMetadata())
    {
        if (!meta.is_app_tool || meta.resource_uri.empty())
            continue;

        addRuntimeResource(resources, seen_resource_uris, RuntimeResource{
            meta.resource_uri,
            "UI resource for " + meta.cmd_name,
            meta.description,
            "text/html",
            [uri = meta.resource_uri]()
            {
                std::string canon, mime, body, err;
                if (fastmcp::readMcpAppResource(uri, canon, mime, body, err))
                    return body;
                return std::string("Error: " + err);
            }
        }, mcp_debug);
    }

    for (const auto& ext : fastmcp::fetchExternalAppResources())
    {
        addRuntimeResource(resources, seen_resource_uris, RuntimeResource{
            ext.uri,
            ext.name,
            ext.description,
            ext.mime_type,
            [uri = ext.uri]()
            {
                std::string canon, mime, body, err;
                if (fastmcp::readMcpAppResource(uri, canon, mime, body, err))
                    return body;
                return std::string("Error: " + err);
            }
        }, mcp_debug);
    }

    if (config.transport_mode == TransportMode::STDIO)
    {
        auto mcp_server = createConfiguredMcpServer(registry, resources, loader);
        runStdioServer(*mcp_server);
        return 0;
    }

    // ── Auxiliary REST server ─────────────────────────────────────────────
    const int rest_port = config.port + 1;
    httplib::Server rest_server;

    fastmcp::registerRestRoutes(rest_server, registry, api_aggregator,
                                config.port, rest_port,
                                config.protocol_mode == ProtocolMode::MCP_ONLY);

    // ── Banner ─────────────────────────────────────────────────────────────
    std::cout << "\n========================================\n"
              << "FastMCP Server  (cppmcp by NextGenX)\n"
              << "========================================\n"
              << "Protocol mode : "
              << StringUtils::protocolModeToString(config.protocol_mode) << "\n\n"
              << "MCP  (cppmcp)       → http://0.0.0.0:" << config.port << "/mcp\n"
              << "REST (httplib)  → http://0.0.0.0:" << rest_port << "/\n\n"
              << "REST routes:\n"
              << "  GET  /              — Homepage\n"
              << "  GET  /swagger       — Swagger UI\n"
              << "  GET  /openapi.json  — Combined OpenAPI\n"
              << "  GET  /openapi.yaml  — YAML OpenAPI\n"
              << "  GET  /openapi/{p}   — Per-plugin spec\n"
              << "  GET  /mcp-apps/*    — Proxy to :6543\n";
    if (config.protocol_mode != ProtocolMode::MCP_ONLY)
        std::cout << "  POST /api/{cmd}     — REST execution\n";
    std::cout << "========================================\n\n";

    // ── Start servers ──────────────────────────────────────────────────────
    std::signal(SIGINT,  handleSignal);
    std::signal(SIGTERM, handleSignal);

    std::unique_ptr<cppmcp::Server> mcp_server;
    std::unique_ptr<cppmcp::transport::HttpServerHandle> mcp_runner;
    if (config.protocol_mode != ProtocolMode::REST_ONLY)
    {
        mcp_server = createConfiguredMcpServer(registry, resources, loader);

        cppmcp::transport::HttpOptions mcp_options;
        mcp_options.bind_address = "0.0.0.0";
        mcp_options.port = static_cast<std::uint16_t>(config.port);
        mcp_options.handler.path = "/mcp";
        mcp_options.mode = cppmcp::transport::HttpMode::dual;
        mcp_options.handler.mode = mcp_options.mode;
        mcp_options.allow_non_loopback = true;
        mcp_options.allow_insecure_remote = true;

        mcp_runner = mcp_server->start_http(mcp_options);
        std::cout << "MCP  server listening on http://0.0.0.0:" << config.port << "\n";
    }

    if (config.protocol_mode != ProtocolMode::MCP_ONLY)
    {
        std::thread([&rest_server, rest_port]()
        {
            std::cout << "REST server listening on http://0.0.0.0:" << rest_port << '\n';
            if (!rest_server.listen("0.0.0.0", rest_port))
                std::cerr << "ERROR: failed to bind REST server on port " << rest_port << '\n';
        }).detach();
    }

    while (!gStopRequested.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(200));

    if (mcp_runner) mcp_runner->stop();
    rest_server.stop();

    return 0;
}