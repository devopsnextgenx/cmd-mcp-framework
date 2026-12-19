cmake_minimum_required(VERSION 3.20)

include(FetchContent)

if(FORCE_RECOMPILE)
  message(STATUS "FORCE_RECOMPILE=ON — wiping FetchContent stamps for cppmcp")
  file(REMOVE_RECURSE
    "${CMAKE_BINARY_DIR}/_deps/cppmcp-subbuild"
    "${CMAKE_BINARY_DIR}/_deps/cppmcp-src"
    "${CMAKE_BINARY_DIR}/_deps/cppmcp-build"
  )
endif()

set(FETCHCONTENT_UPDATES_DISCONNECTED ON)

FetchContent_Declare(
  cppmcp
  GIT_REPOSITORY https://github.com/devopsnextgenx/nextgenx-mcp-sdk.git
  GIT_TAG        main
  GIT_SHALLOW    TRUE
  GIT_PROGRESS   FALSE
)

set(CPPMCP_BUILD_SHARED    OFF CACHE BOOL "" FORCE)
set(CPPMCP_BUILD_STATIC    ON  CACHE BOOL "" FORCE)
set(CPPMCP_BUILD_TESTS     OFF CACHE BOOL "" FORCE)
set(CPPMCP_BUILD_EXAMPLES  OFF CACHE BOOL "" FORCE)
set(CPPMCP_BUILD_FUZZERS   OFF CACHE BOOL "" FORCE)
set(CPPMCP_WITH_TLS        OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING          OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(cppmcp)

add_library(mcp_sdk SHARED
  src/McpProviderRegistry.cpp
)

target_include_directories(mcp_sdk
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_features(mcp_sdk PUBLIC cxx_std_20)

target_link_libraries(mcp_sdk
  PUBLIC
    cppmcp::server
)

target_compile_definitions(mcp_sdk
  PRIVATE
    MCPSDK_BUILDING_LIBRARY
)
