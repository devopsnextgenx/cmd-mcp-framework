# ---------------------------------------------------------------------------
# fastmcp_server — CMakeLists.txt
#
# MCP layer     → cppmcp       (devopsnextgenx/nextgenx-mcp-sdk, C++20)
# REST layer    → cpp-httplib  (already fetched at root level)
# ---------------------------------------------------------------------------

cmake_minimum_required(VERSION 3.20)

# ---------------------------------------------------------------------------
# fastmcp_server executable
# ---------------------------------------------------------------------------

# Collect all source and header files; CMake will recompile only changed TUs.
file(GLOB_RECURSE FASTMCP_SOURCES
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)
file(GLOB_RECURSE FASTMCP_HEADERS
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp"
)

add_executable(fastmcp_server
  ${FASTMCP_SOURCES}
  ${FASTMCP_HEADERS}   # listed so IDEs and Ninja track header changes
)

target_include_directories(fastmcp_server PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

# Mark headers as private so they participate in dependency tracking
set_target_properties(fastmcp_server PROPERTIES
  CXX_SCAN_FOR_MODULES OFF  # explicit header list above is sufficient
)

target_compile_features(fastmcp_server PRIVATE cxx_std_17)

target_link_libraries(fastmcp_server
  PRIVATE
    cmd_sdk
    mcp_sdk
    cppmcp::server
    cppmcp::transport_http
    cppmcp::transport_stdio
    nlohmann_json::nlohmann_json
)

# cpp-httplib target variants across package managers / FetchContent
if(TARGET httplib::httplib)
  target_link_libraries(fastmcp_server PRIVATE httplib::httplib)
elseif(TARGET httplib)
  target_link_libraries(fastmcp_server PRIVATE httplib)
elseif(DEFINED cpp_httplib_SOURCE_DIR)
  # Header-only fallback: add include path; header changes tracked via FASTMCP_HEADERS glob
  target_include_directories(fastmcp_server PRIVATE ${cpp_httplib_SOURCE_DIR})
endif()

target_compile_definitions(fastmcp_server
  PRIVATE
    CMDSDK_SERVER_PORT=5432
    CMDSDK_SAMPLE_PLUGIN_NAME="${CMAKE_SHARED_LIBRARY_PREFIX}math_cmd_provider${CMAKE_SHARED_LIBRARY_SUFFIX}"
)

add_subdirectory("${CMAKE_SOURCE_DIR}/projects/plugins/mcp_feature_samples"
                 "${CMAKE_CURRENT_BINARY_DIR}/mcp_feature_samples")