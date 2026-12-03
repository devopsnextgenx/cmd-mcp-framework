#include "FastMcpLogger.hpp"
#include "FastMcpStringUtils.hpp"

#include <iostream>
#include <mutex>

namespace fastmcp
{

std::mutex gLogMutex;

void logDiag(const std::string& area, const std::string& message)
{
    std::lock_guard<std::mutex> lock(gLogMutex);
    std::cout << "[" << FastMcpStringUtils::nowUtcIso8601() << "] ["
              << area << "] " << message << '\n';
}

} // namespace fastmcp