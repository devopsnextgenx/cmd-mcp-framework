#pragma once
#include <mutex>
#include <string>

namespace fastmcp
{

// Defined in FastMcpLogger.cpp
extern std::mutex gLogMutex;

void logDiag(const std::string& area, const std::string& message);

} // namespace fastmcp