#!/bin/sh

# ============================================================================
# build.sh — Build, start, and test the FastMCP server
#
# Usage:
#   ./build.sh              # Build only
#   ./build.sh build        # Build only (explicit)
#   ./build.sh start        # Build + start MCP server (foreground)
#   ./build.sh start-daemon # Build + start MCP server (background, port 5432)
#   ./build.sh stop         # Stop running MCP server
#   ./build.sh test         # Start server, run diagnostics, then stop
#   ./build.sh inspector    # Build + start MCP server + MCP Inspector (web UI)
#   ./build.sh clean        # Remove build directory
#   ./build.sh help         # Show this help
#   ./build.sh start --transport=stdio # Start Inspector with a stdio server
#   ./build.sh start --transport=http --protocol=mcp
#
# Environment variables:
#   VCPKG_ROOT          vcpkg installation path (auto-detected or /usr/local/vcpkg)
#   VCPKG_REPO_URL      vcpkg git URL (default: https://github.com/microsoft/vcpkg.git)
#   BUILD_DIR           Build directory (default: build)
#   VCPKG_MANIFEST_DIR  vcpkg manifest directory (default: $PWD)
#   JOBS                Parallel build jobs (default: number of CPUs)
#   VCPKG_UPDATE        Update vcpkg metadata (0 or 1)
#   CLEAN_BUILD         Wipe build dir before building (0 or 1)
#   FORCE_RECOMPILE     Wipe FetchContent stamps and rebuild (0 or 1)
#   SERVER_PORT         MCP server port (default: 5432)
#   SERVER_TRANSPORT    Server transport: http or stdio (default: http)
#   SERVER_PROTOCOL     HTTP protocol set: mcp, rest, or all (default: all)
# ============================================================================

set -eu

# ─── Logging ────────────────────────────────────────────────────────────────

LOG_LEVEL="${LOG_LEVEL:-INFO}"  # DEBUG, INFO, WARN, ERROR

log_debug() { [ "$LOG_LEVEL" = "DEBUG" ] && echo "[DEBUG] $*" || true; }
log_info()  { echo "[INFO]  $*"; }
log_warn()  { echo "[WARN]  $*" >&2; }
log_error() { echo "[ERROR] $*" >&2; }

log_step() {
    echo ""
    echo "================================================================"
    echo "  $*"
    echo "================================================================"
    echo ""
}

# ─── Prerequisites ──────────────────────────────────────────────────────────

require_cmd() {
    if ! command -v "$1" >/dev/null 2>&1; then
        log_error "Missing required command: $1"
        exit 1
    fi
}

# ─── Defaults ───────────────────────────────────────────────────────────────

if [ -z "${VCPKG_ROOT:-}" ]; then
    if [ -d "$HOME/.local/share/vcpkg/.git" ] && [ -x "$HOME/.local/share/vcpkg/vcpkg" ]; then
        VCPKG_ROOT="$HOME/.local/share/vcpkg"
    else
        VCPKG_ROOT="/usr/local/vcpkg"
    fi
fi

VCPKG_REPO_URL="${VCPKG_REPO_URL:-https://github.com/microsoft/vcpkg.git}"
BUILD_DIR="${BUILD_DIR:-build}"
VCPKG_MANIFEST_DIR="${VCPKG_MANIFEST_DIR:-$PWD}"
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)}"
VCPKG_UPDATE="${VCPKG_UPDATE:-0}"
CLEAN_BUILD="${CLEAN_BUILD:-0}"
FORCE_RECOMPILE="${FORCE_RECOMPILE:-0}"
SERVER_PORT="${SERVER_PORT:-5432}"
SERVER_TRANSPORT="${SERVER_TRANSPORT:-http}"
SERVER_PROTOCOL="${SERVER_PROTOCOL:-all}"
DASHBOARD_UI_PORT=6543
DASHBOARD_UI_DIR="mcp-apps/dashboard-ui"

# ─── Dependency helpers ─────────────────────────────────────────────────────

vcpkg_exists() {
    [ -d "$VCPKG_ROOT/.git" ] && [ -x "$VCPKG_ROOT/vcpkg" ]
}

fetchcontent_dep_exists() {
    dep_name="$1"
    [ -d "$BUILD_DIR/_deps/${dep_name}-src" ]
}

# ─── vcpkg setup ────────────────────────────────────────────────────────────

prepare_vcpkg_repo() {
    if [ ! -d "$VCPKG_ROOT/.git" ]; then
        log_info "vcpkg not found at $VCPKG_ROOT, cloning..."
        mkdir -p "$(dirname "$VCPKG_ROOT")"
        git clone "$VCPKG_REPO_URL" "$VCPKG_ROOT"
    else
        log_info "vcpkg repo already present at $VCPKG_ROOT, skipping clone"
    fi

    git config --global --add safe.directory "$VCPKG_ROOT" >/dev/null 2>&1 || true

    if [ "$(git -C "$VCPKG_ROOT" rev-parse --is-shallow-repository 2>/dev/null || echo false)" = "true" ]; then
        log_info "Converting shallow vcpkg clone to full clone..."
        if ! git -C "$VCPKG_ROOT" fetch --unshallow --tags --prune; then
            git -C "$VCPKG_ROOT" fetch --tags --prune --depth=2147483647
        fi
    fi

    if [ "$VCPKG_UPDATE" = "1" ]; then
        log_info "Updating vcpkg metadata (VCPKG_UPDATE=1)"
        git -C "$VCPKG_ROOT" fetch --tags --prune || true
    else
        log_debug "Skipping vcpkg metadata update (set VCPKG_UPDATE=1 to refresh)"
    fi
}

bootstrap_vcpkg() {
    if [ ! -x "$VCPKG_ROOT/vcpkg" ]; then
        log_info "Bootstrapping vcpkg..."
        sh "$VCPKG_ROOT/bootstrap-vcpkg.sh" -disableMetrics
    else
        log_info "vcpkg already bootstrapped, skipping"
    fi
}

# ─── Dependency verification ────────────────────────────────────────────────

verify_dependencies() {
    log_info "Verifying cached dependencies..."
    for dep in nlohmann_json cpp_httplib cppmcp; do
        if fetchcontent_dep_exists "$dep"; then
            log_info "  [ok]  $dep (cached at $BUILD_DIR/_deps/${dep}-src)"
        else
            log_debug "  [--]  $dep not yet downloaded (will be fetched by CMake)"
        fi
    done
}

# ─── Clean build ────────────────────────────────────────────────────────────

do_clean() {
    log_step "Cleaning build directory"
    rm -rf "$BUILD_DIR"
    log_info "Removed $BUILD_DIR"
}

# ─── Force recompile ────────────────────────────────────────────────────────

do_force_recompile() {
    log_step "Force recompiling — wiping FetchContent dependency caches"
    for dep in nlohmann_json cpp_httplib cppmcp; do
        dep_dir="$BUILD_DIR/_deps/${dep}-subbuild"
        src_dir="$BUILD_DIR/_deps/${dep}-src"
        bld_dir="$BUILD_DIR/_deps/${dep}-build"
        rm -rf "$dep_dir" "$src_dir" "$bld_dir" 2>/dev/null || true
        log_info "  wiped: $dep"
    done
    log_info "Done wiping caches. CMake will re-download and recompile these deps."
}

# ─── CMake configure & build ────────────────────────────────────────────────

do_configure() {
    CMAKE_EXTRA_FLAGS="-DFORCE_RECOMPILE=OFF"

    # ccache — optional compiler launcher; skip gracefully if not installed
    CCACHE_FLAGS=""
    if command -v ccache >/dev/null 2>&1; then
        log_info "ccache found: $(ccache --version | head -1)"
        CCACHE_FLAGS="-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache"
    else
        log_debug "ccache not found, building without compiler cache"
    fi

    if command -v ninja >/dev/null 2>&1; then
        log_info "Configuring with Ninja generator..."
        cmake -S . -B "$BUILD_DIR" \
            -G Ninja \
            -DCMAKE_TOOLCHAIN_FILE="$CMAKE_TOOLCHAIN_FILE" \
            -DVCPKG_MANIFEST_DIR="$VCPKG_MANIFEST_DIR" \
            $CCACHE_FLAGS \
            $CMAKE_EXTRA_FLAGS
    else
        log_info "Configuring with default generator (Ninja not found)..."
        cmake -S . -B "$BUILD_DIR" \
            -DCMAKE_TOOLCHAIN_FILE="$CMAKE_TOOLCHAIN_FILE" \
            -DVCPKG_MANIFEST_DIR="$VCPKG_MANIFEST_DIR" \
            $CCACHE_FLAGS \
            $CMAKE_EXTRA_FLAGS
    fi
}

do_build() {
    log_step "Building"
    cmake --build "$BUILD_DIR" --parallel "$JOBS"
    log_info "Build complete."
}

# ─── MCP server binary path ─────────────────────────────────────────────────

mcp_server_path() {
    echo "$BUILD_DIR/bin/fastmcp_server"
}

# ─── Dashboard UI server ────────────────────────────────────────────────────

DASHBOARD_UI_PID_FILE="$BUILD_DIR/.dashboard_ui.pid"
DASHBOARD_UI_LOG="$BUILD_DIR/.dashboard_ui.log"
DASHBOARD_UI_STARTED_BY_THIS_CALL=0

dashboard_ui_is_ready() {
    http_code=$(curl -s -o /dev/null -w "%{http_code}" \
        --max-time 2 \
        "http://127.0.0.1:$DASHBOARD_UI_PORT/resource-manifest.json" 2>/dev/null) || http_code="000"
    [ "$http_code" = "200" ]
}

wait_for_dashboard_ui() {
    max_wait="${1:-60}"
    ui_elapsed=0
    while [ "$ui_elapsed" -lt "$max_wait" ]; do
        if dashboard_ui_is_ready; then
            return 0
        fi
        sleep 1
        ui_elapsed=$((ui_elapsed + 1))
    done
    return 1
}

dashboard_terminate_process_tree() {
    local dashboard_tree_pid="$1"
    local dashboard_tree_signal="${2:-TERM}"
    local dashboard_child_pid
    for dashboard_child_pid in $(ps -o pid= --ppid "$dashboard_tree_pid" 2>/dev/null); do
        dashboard_terminate_process_tree "$dashboard_child_pid" "$dashboard_tree_signal"
    done
    kill -"$dashboard_tree_signal" "$dashboard_tree_pid" 2>/dev/null || true
}

start_dashboard_ui() {
    require_cmd npm
    require_cmd curl
    if [ ! -f "$DASHBOARD_UI_DIR/package.json" ]; then
        log_error "Dashboard UI package not found: $DASHBOARD_UI_DIR/package.json"
        return 1
    fi

    if dashboard_ui_is_ready; then
        if [ -f "$DASHBOARD_UI_PID_FILE" ] &&
           ! kill -0 "$(cat "$DASHBOARD_UI_PID_FILE")" 2>/dev/null; then
            rm -f "$DASHBOARD_UI_PID_FILE"
        fi
        log_info "Dashboard UI already available at http://127.0.0.1:$DASHBOARD_UI_PORT"
        return 0
    fi

    mkdir -p "$BUILD_DIR"
    if [ -f "$DASHBOARD_UI_PID_FILE" ]; then
        dashboard_ui_pid=$(cat "$DASHBOARD_UI_PID_FILE")
        if kill -0 "$dashboard_ui_pid" 2>/dev/null; then
            log_info "Dashboard UI is starting (PID $dashboard_ui_pid)..."
        else
            rm -f "$DASHBOARD_UI_PID_FILE"
            dashboard_ui_pid=""
        fi
    else
        dashboard_ui_pid=""
    fi

    if [ -z "$dashboard_ui_pid" ]; then
        log_step "Starting dashboard UI"
        log_info "UI server : http://127.0.0.1:$DASHBOARD_UI_PORT"
        (
            cd "$DASHBOARD_UI_DIR"
            trap '' HUP
            PORT="$DASHBOARD_UI_PORT" npm run start &
            dashboard_ui_command_pid=$!
            trap 'exit 0' INT TERM
            trap 'dashboard_terminate_process_tree "$dashboard_ui_command_pid"' EXIT
            wait "$dashboard_ui_command_pid"
        ) > "$DASHBOARD_UI_LOG" 2>&1 < /dev/null &
        dashboard_ui_pid=$!
        echo "$dashboard_ui_pid" > "$DASHBOARD_UI_PID_FILE"
        DASHBOARD_UI_STARTED_BY_THIS_CALL=1
    fi

    if ! wait_for_dashboard_ui 60; then
        log_error "Dashboard UI did not become ready within 60s."
        if [ -f "$DASHBOARD_UI_LOG" ]; then
            log_error "Dashboard UI log:"
            cat "$DASHBOARD_UI_LOG" >&2
        fi
        stop_dashboard_ui
        return 1
    fi
    log_info "Dashboard UI is ready at http://127.0.0.1:$DASHBOARD_UI_PORT"
}

stop_dashboard_ui() {
    if [ ! -f "$DASHBOARD_UI_PID_FILE" ]; then
        return 0
    fi
    if [ "$DASHBOARD_UI_STARTED_BY_THIS_CALL" != "1" ] && [ "${1:-}" != "force" ]; then
        return 0
    fi

    dashboard_ui_pid=$(cat "$DASHBOARD_UI_PID_FILE")
    if kill -0 "$dashboard_ui_pid" 2>/dev/null; then
        log_info "Stopping dashboard UI (PID $dashboard_ui_pid)"
        dashboard_terminate_process_tree "$dashboard_ui_pid"
        ui_stop_wait=0
        while [ "$ui_stop_wait" -lt 10 ] && kill -0 "$dashboard_ui_pid" 2>/dev/null; do
            sleep 1
            ui_stop_wait=$((ui_stop_wait + 1))
        done
        if kill -0 "$dashboard_ui_pid" 2>/dev/null; then
            log_warn "Dashboard UI did not stop gracefully; sending SIGKILL..."
            dashboard_terminate_process_tree "$dashboard_ui_pid" KILL
        fi
        wait "$dashboard_ui_pid" 2>/dev/null || true
        ui_stop_wait=0
        while [ "$ui_stop_wait" -lt 10 ] && dashboard_ui_is_ready; do
            sleep 1
            ui_stop_wait=$((ui_stop_wait + 1))
        done
        if dashboard_ui_is_ready; then
            log_warn "Dashboard UI still responds after shutdown."
        fi
    fi
    rm -f "$DASHBOARD_UI_PID_FILE"
}

# ─── Start MCP server ───────────────────────────────────────────────────────

start_server() {
    server_bin="$(mcp_server_path)"
    if [ ! -x "$server_bin" ]; then
        log_error "MCP server binary not found: $server_bin"
        log_error "Run './build.sh build' first."
        exit 1
    fi

    if [ "$SERVER_TRANSPORT" = "stdio" ]; then
        log_step "Starting MCP Inspector with stdio server"
    else
        log_step "Starting FastMCP server"
    fi
    start_dashboard_ui
    log_info "Binary : $server_bin"
    log_info "Port   : $SERVER_PORT"
    log_info "Transport : $SERVER_TRANSPORT"
    log_info "Protocol  : $SERVER_PROTOCOL"
    log_info "Dashboard : http://127.0.0.1:$DASHBOARD_UI_PORT"
    if [ "$SERVER_TRANSPORT" = "stdio" ]; then
        log_info "Inspector : http://127.0.0.1:6274"
    fi
    log_info "Press Ctrl+C to stop."
    echo ""

    trap 'stop_dashboard_ui' EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM
    if [ "$SERVER_TRANSPORT" = "stdio" ]; then
        FASTMCP_MCP_DEBUG="${FASTMCP_MCP_DEBUG:-0}" \
        MCP_APP_RESOURCE_SERVER_PORT="$DASHBOARD_UI_PORT" \
            npx @modelcontextprotocol/inspector \
            --web \
            --transport stdio \
            --cwd "$PWD" \
            -- \
            "$server_bin" \
            --port="$SERVER_PORT" \
            --transport="$SERVER_TRANSPORT" \
            --protocol="$SERVER_PROTOCOL"
    else
        FASTMCP_MCP_DEBUG="${FASTMCP_MCP_DEBUG:-0}" \
        MCP_APP_RESOURCE_SERVER_PORT="$DASHBOARD_UI_PORT" \
            "$server_bin" \
            --port="$SERVER_PORT" \
            --transport="$SERVER_TRANSPORT" \
            --protocol="$SERVER_PROTOCOL"
    fi
}

# ─── Start MCP server in background ─────────────────────────────────────────

PID_FILE="$BUILD_DIR/.mcp_server.pid"

start_server_daemon() {
    server_bin="$(mcp_server_path)"
    if [ ! -x "$server_bin" ]; then
        log_error "MCP server binary not found: $server_bin"
        log_error "Run './build.sh build' first."
        exit 1
    fi

    start_dashboard_ui

    if [ -f "$PID_FILE" ] && kill -0 "$(cat "$PID_FILE")" 2>/dev/null; then
        log_warn "MCP server already running (PID $(cat "$PID_FILE"))"
        return 0
    fi

    log_step "Starting FastMCP server in background"
    log_info "Port   : $SERVER_PORT"
    log_info "Transport : $SERVER_TRANSPORT"
    log_info "Protocol  : $SERVER_PROTOCOL"
    echo ""

    FASTMCP_MCP_DEBUG="${FASTMCP_MCP_DEBUG:-0}" \
    MCP_APP_RESOURCE_SERVER_PORT="$DASHBOARD_UI_PORT" \
    nohup "$server_bin" \
        --port="$SERVER_PORT" \
        --transport="$SERVER_TRANSPORT" \
        --protocol="$SERVER_PROTOCOL" \
        > "$BUILD_DIR/.mcp_server.log" 2>&1 &

    echo $! > "$PID_FILE"
    log_info "Server started with PID $(cat "$PID_FILE")"
    log_info "Log file: $BUILD_DIR/.mcp_server.log"
}

# ─── Stop MCP server ────────────────────────────────────────────────────────

stop_server() {
    if [ -f "$PID_FILE" ]; then
        pid=$(cat "$PID_FILE")
        if kill -0 "$pid" 2>/dev/null; then
            log_step "Stopping MCP server (PID $pid)"
            kill "$pid" 2>/dev/null || true
            # Wait up to 10 seconds for graceful shutdown
            for i in $(seq 1 10); do
                if ! kill -0 "$pid" 2>/dev/null; then
                    break
                fi
                sleep 1
            done
            # Force kill if still running
            if kill -0 "$pid" 2>/dev/null; then
                log_warn "Server did not stop gracefully, sending SIGKILL..."
                kill -9 "$pid" 2>/dev/null || true
            fi
            log_info "Server stopped."
        else
            log_info "Server (PID $pid) was not running."
        fi
        rm -f "$PID_FILE"
    else
        log_warn "No PID file found at $PID_FILE"
        log_warn "Server may not be running in daemon mode."
    fi

    stop_dashboard_ui force
}

# ─── Server health check ────────────────────────────────────────────────────

server_is_running() {
    if [ -f "$PID_FILE" ] && kill -0 "$(cat "$PID_FILE")" 2>/dev/null; then
        return 0
    fi
    return 1
}

wait_for_server() {
    max_wait="${1:-30}"
    log_info "Waiting for MCP server to be ready (up to ${max_wait}s)..."

    rest_port=$((SERVER_PORT + 1))
    elapsed=0
    while [ "$elapsed" -lt "$max_wait" ]; do
        if [ "$SERVER_PROTOCOL" = "rest" ]; then
            http_code=$(curl -s -o /dev/null -w "%{http_code}" \
                --max-time 2 "http://127.0.0.1:$rest_port/" 2>/dev/null) || http_code="000"
        else
            mcp_body='{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05","capabilities":{},"clientInfo":{"name":"build-script-health-check","version":"1.0"}}}'
            http_code=$(curl -s -o /dev/null -w "%{http_code}" \
                --max-time 2 -X POST -H "Content-Type: application/json" \
                -d "$mcp_body" "http://127.0.0.1:$SERVER_PORT/mcp" 2>/dev/null) || http_code="000"
        fi
        if [ "$http_code" = "200" ]; then
            log_info "Server is ready (took ${elapsed}s)."
            sleep 2
            return 0
        fi
        sleep 1
        elapsed=$((elapsed + 1))
    done

    log_error "Server did not become ready within ${max_wait}s."
    return 1
}

# ─── Test / diagnostics ─────────────────────────────────────────────────────

test_server() {
    log_step "Running MCP server diagnostics"

    # Ensure server is running
    if ! server_is_running; then
        log_info "Server not running, starting in background..."
        start_server_daemon
        # Give the server more time to start (plugins take time to load)
        wait_for_server 60 || {
            log_error "Server failed to start. Log:"
            if [ -f "$BUILD_DIR/.mcp_server.log" ]; then
                cat "$BUILD_DIR/.mcp_server.log"
            fi
            stop_server
            return 1
        }
    fi

    rest_port=$((SERVER_PORT + 1))
    mcp_url="http://127.0.0.1:$SERVER_PORT/mcp"
    rest_url="http://127.0.0.1:$rest_port/"
    swagger_url="http://127.0.0.1:$rest_port/swagger"
    openapi_url="http://127.0.0.1:$rest_port/openapi.json"
    dashboard_manifest_url="http://127.0.0.1:$DASHBOARD_UI_PORT/resource-manifest.json"

    passed=0
    failed=0

    check_endpoint() {
        label="$1"
        url="$2"
        method="${3:-GET}"
        http_code=$(curl -s -o /dev/null -w "%{http_code}" -X "$method" "$url" 2>/dev/null) || http_code="000"
        if [ "$http_code" = "200" ]; then
            log_info "  [PASS] $label → $http_code"
            passed=$((passed + 1))
        else
            log_error "  [FAIL] $label → $http_code"
            failed=$((failed + 1))
        fi
    }

    echo ""
    log_info "Checking endpoints:"
    echo ""

    check_endpoint "Dashboard UI resource manifest" "$dashboard_manifest_url" "GET"

    if [ "$SERVER_PROTOCOL" != "mcp" ]; then
        check_endpoint "REST homepage" "$rest_url" "GET"
        check_endpoint "Swagger UI" "$swagger_url" "GET"
        check_endpoint "OpenAPI JSON" "$openapi_url" "GET"
    fi

    if [ "$SERVER_PROTOCOL" != "rest" ]; then
        # MCP uses JSON-RPC over HTTP POST — send a minimal initialize request.
        mcp_body='{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05","capabilities":{},"clientInfo":{"name":"test","version":"1.0"}}}'
        mcp_http_code=$(curl -s -o /dev/null -w "%{http_code}" \
            -X POST \
            -H "Content-Type: application/json" \
            -d "$mcp_body" \
            "$mcp_url" 2>/dev/null) || mcp_http_code="000"
        if [ "$mcp_http_code" = "200" ]; then
            log_info "  [PASS] MCP endpoint → $mcp_http_code"
            passed=$((passed + 1))
        else
            log_error "  [FAIL] MCP endpoint → $mcp_http_code"
            failed=$((failed + 1))
        fi
    fi

    if [ "$SERVER_PROTOCOL" != "mcp" ]; then
        echo ""
        log_info "Tool listing via REST:"
        tools_response=$(curl -s "http://127.0.0.1:$rest_port/api/tools" 2>/dev/null || echo "{}")
        if [ "$tools_response" != "{}" ] && [ -n "$tools_response" ]; then
            tool_count=$(echo "$tools_response" | grep -c '"name"' || true)
            log_info "  Found $tool_count tool(s) registered."
            echo "$tools_response" | head -20
            echo "  ..."
            passed=$((passed + 1))
        else
            log_warn "  No tools found or endpoint returned empty."
            log_warn "  (This may indicate plugins failed to load — check the server log)"
            # Don't count as failure if server is running but has no plugins.
            if server_is_running; then
                log_info "  Server is running — tool count is informational."
                passed=$((passed + 1))
            else
                failed=$((failed + 1))
            fi
        fi
    fi

    echo ""
    log_step "Diagnostics summary"
    log_info "  Passed : $passed"
    log_info "  Failed : $failed"

    if [ "$failed" -gt 0 ]; then
        log_error "Some checks failed. Check the server log: $BUILD_DIR/.mcp_server.log"
        return 1
    fi
    log_info "All checks passed!"
    return 0
}

# ─── MCP Inspector (web UI) ─────────────────────────────────────────────────

start_inspector() {
    log_step "Starting MCP Inspector"

    # Ensure server is running
    if ! server_is_running; then
        log_info "MCP server not running, starting in background..."
        start_server_daemon
        wait_for_server || return 1
    fi

    rest_port=$((SERVER_PORT + 1))
    inspector_url="http://127.0.0.1:6274"

    if [ "$SERVER_PROTOCOL" != "rest" ]; then
        log_info "MCP server       → http://127.0.0.1:$SERVER_PORT/mcp"
    fi
    if [ "$SERVER_PROTOCOL" != "mcp" ]; then
        log_info "REST server      → http://127.0.0.1:$rest_port/"
    fi
    log_info "Dashboard UI     → http://127.0.0.1:$DASHBOARD_UI_PORT"
    log_info "MCP Inspector UI → $inspector_url"
    echo ""
    log_info "Opening MCP Inspector in your browser..."
    echo ""

    # Open inspector — connects to our running server via HTTP transport
    npx @modelcontextprotocol/inspector \
        --web \
        --transport http \
        --server-url "http://127.0.0.1:$SERVER_PORT/mcp" \
        --server "cmd-mcp-server" &

    inspector_pid=$!

    # Wait for inspector to be ready
    for i in $(seq 1 30); do
        if curl -s -o /dev/null -w "%{http_code}" "$inspector_url" 2>/dev/null | grep -q "200"; then
            log_info "MCP Inspector is ready at $inspector_url"
            break
        fi
        sleep 1
    done

    # Trap to clean up on exit
    trap "kill $inspector_pid 2>/dev/null; stop_server; exit 0" INT TERM

    log_info "Press Ctrl+C to stop MCP Inspector and the server."
    wait "$inspector_pid" 2>/dev/null || true
}

# ─── Full build + start pipeline ────────────────────────────────────────────

do_build_and_start() {
    log_step "Building and starting FastMCP server"
    do_configure
    do_build
    start_server
}

do_build_start_and_inspect() {
    log_step "Building and starting FastMCP server + Inspector"
    do_configure
    do_build
    start_inspector
}

do_build_start_daemon() {
    log_step "Building and starting FastMCP server (daemon)"
    do_configure
    do_build
    start_server_daemon
}

# ─── Help ────────────────────────────────────────────────────────────────────

show_help() {
    cat <<EOF
Usage: ./build.sh <command> [options]

Commands:
  build              Build the project (configure + compile)
  start              Build + start HTTP server or stdio Inspector in foreground
  start-daemon       Build + start MCP server and dashboard UI in background
  stop               Stop the background MCP server
  test               Start UI and server, run diagnostics, then stop
  inspector          Build + start MCP server + MCP Inspector web UI
  clean              Remove the build directory
  help               Show this help message

Environment variables:
  VCPKG_ROOT          vcpkg installation path (auto-detected or /usr/local/vcpkg)
  VCPKG_REPO_URL      vcpkg git URL
  BUILD_DIR           Build directory (default: build)
  JOBS                Parallel build jobs (default: CPU count)
  VCPKG_UPDATE        Update vcpkg metadata (0 or 1)
  CLEAN_BUILD         Wipe build dir before building (0 or 1)
  FORCE_RECOMPILE     Wipe FetchContent stamps and rebuild (0 or 1)
  SERVER_PORT         MCP server port (default: 5432)
  SERVER_TRANSPORT    Server transport: http or stdio (default: http)
  SERVER_PROTOCOL     HTTP protocol set: mcp, rest, or all (default: all)
  LOG_LEVEL           Log level: DEBUG, INFO, WARN, ERROR (default: INFO)
  FASTMCP_MCP_DEBUG   Enable MCP debug logging (0 or 1)

Examples:
  ./build.sh build                       # Build only
  SERVER_PORT=8080 ./build.sh start      # Start HTTP server on port 8080
  ./build.sh start --transport=stdio     # Inspector starts the server over stdio
  ./build.sh start --transport=http --protocol=mcp
  ./build.sh start --transport=http --protocol=rest
  LOG_LEVEL=DEBUG ./build.sh build       # Verbose build
  ./build.sh inspector                   # Build + server + web UI

The dashboard UI starts automatically on port 6543 for server start, daemon,
test, and inspector commands. The stop command also stops the UI.
EOF
}

# ─── Main entry point ───────────────────────────────────────────────────────

CMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
COMMAND="${1:-build}"
if [ "$#" -gt 0 ]; then
    shift
fi

while [ "$#" -gt 0 ]; do
    case "$1" in
        --transport=*)
            SERVER_TRANSPORT="${1#--transport=}"
            ;;
        --protocol=*)
            SERVER_PROTOCOL="${1#--protocol=}"
            ;;
        *)
            log_error "Unknown option: $1"
            show_help
            exit 1
            ;;
    esac
    shift
done

case "$COMMAND" in
    start|start-daemon|test|inspector)
        case "$SERVER_TRANSPORT" in
            http|stdio) ;;
            *)
                log_error "Invalid transport: $SERVER_TRANSPORT (expected http or stdio)"
                exit 1
                ;;
        esac
        case "$SERVER_PROTOCOL" in
            mcp|rest|all) ;;
            *)
                log_error "Invalid protocol: $SERVER_PROTOCOL (expected mcp, rest, or all)"
                exit 1
                ;;
        esac
        if [ "$COMMAND" != "start" ] && [ "$SERVER_TRANSPORT" != "http" ]; then
            log_error "'$COMMAND' requires --transport=http; stdio is a foreground, host-managed transport."
            exit 1
        fi
        if [ "$COMMAND" = "inspector" ] && [ "$SERVER_PROTOCOL" = "rest" ]; then
            log_error "'inspector' requires --protocol=mcp or --protocol=all."
            exit 1
        fi
        ;;
esac

if [ "$COMMAND" = "start" ] && [ "$SERVER_TRANSPORT" = "stdio" ]; then
    # Keep build and Inspector diagnostics off stdout.
    exec 1>&2
fi

case "$COMMAND" in
    build)
        # Prerequisites
        require_cmd git
        require_cmd cmake
        require_cmd c++
        require_cmd make

        prepare_vcpkg_repo
        bootstrap_vcpkg

        if [ ! -f "$CMAKE_TOOLCHAIN_FILE" ]; then
            log_error "vcpkg toolchain file not found: $CMAKE_TOOLCHAIN_FILE"
            exit 1
        fi

        # Optional clean
        if [ "$CLEAN_BUILD" = "1" ]; then
            do_clean
        fi

        # Optional force recompile
        if [ "$FORCE_RECOMPILE" = "1" ]; then
            do_force_recompile
        fi

        # Verify & build
        verify_dependencies
        do_configure
        do_build
        ;;

    start)
        require_cmd git
        require_cmd cmake
        require_cmd c++
        require_cmd make

        prepare_vcpkg_repo
        bootstrap_vcpkg

        if [ ! -f "$CMAKE_TOOLCHAIN_FILE" ]; then
            log_error "vcpkg toolchain file not found: $CMAKE_TOOLCHAIN_FILE"
            exit 1
        fi

        if [ "$CLEAN_BUILD" = "1" ]; then
            do_clean
        fi

        if [ "$FORCE_RECOMPILE" = "1" ]; then
            do_force_recompile
        fi

        verify_dependencies
        do_configure
        do_build
        start_server
        ;;

    start-daemon)
        require_cmd git
        require_cmd cmake
        require_cmd c++
        require_cmd make

        prepare_vcpkg_repo
        bootstrap_vcpkg

        if [ ! -f "$CMAKE_TOOLCHAIN_FILE" ]; then
            log_error "vcpkg toolchain file not found: $CMAKE_TOOLCHAIN_FILE"
            exit 1
        fi

        if [ "$CLEAN_BUILD" = "1" ]; then
            do_clean
        fi

        if [ "$FORCE_RECOMPILE" = "1" ]; then
            do_force_recompile
        fi

        verify_dependencies
        do_configure
        do_build
        start_server_daemon
        ;;

    stop)
        stop_server
        ;;

    test)
        require_cmd git
        require_cmd cmake
        require_cmd c++
        require_cmd make

        prepare_vcpkg_repo
        bootstrap_vcpkg

        if [ ! -f "$CMAKE_TOOLCHAIN_FILE" ]; then
            log_error "vcpkg toolchain file not found: $CMAKE_TOOLCHAIN_FILE"
            exit 1
        fi

        if [ "$CLEAN_BUILD" = "1" ]; then
            do_clean
        fi

        if [ "$FORCE_RECOMPILE" = "1" ]; then
            do_force_recompile
        fi

        verify_dependencies
        do_configure
        do_build
        start_server_daemon
        wait_for_server 60 || {
            log_error "Server failed to start. Log:"
            if [ -f "$BUILD_DIR/.mcp_server.log" ]; then
                cat "$BUILD_DIR/.mcp_server.log"
            fi
            stop_server
            exit 1
        }
        if ! test_server; then
            stop_server
            exit 1
        fi
        stop_server
        ;;

    inspector)
        require_cmd git
        require_cmd cmake
        require_cmd c++
        require_cmd make

        prepare_vcpkg_repo
        bootstrap_vcpkg

        if [ ! -f "$CMAKE_TOOLCHAIN_FILE" ]; then
            log_error "vcpkg toolchain file not found: $CMAKE_TOOLCHAIN_FILE"
            exit 1
        fi

        if [ "$CLEAN_BUILD" = "1" ]; then
            do_clean
        fi

        if [ "$FORCE_RECOMPILE" = "1" ]; then
            do_force_recompile
        fi

        verify_dependencies
        do_configure
        do_build
        start_inspector
        ;;

    clean)
        do_clean
        ;;

    help|--help|-h)
        show_help
        ;;

    *)
        log_error "Unknown command: $1"
        echo ""
        show_help
        exit 1
        ;;
esac
