// errors.hpp — unified error hierarchy for cdp-cli.
//
// All public error types live here so callers can find them in one place:
//
//   CdpError        — CDP-level: bad method response, connection drop, timeout
//   PlatformError  — Platform-level: process spawn, file I/O, browser not found
#pragma once

#include <stdexcept>
#include <string>

namespace cdpcli {

// Thrown when CDP returns an error response, or when the WebSocket is
// disconnected during a blocking call.
class CdpError : public std::runtime_error {
public:
    explicit CdpError(const std::string& msg) : std::runtime_error(msg) {}
};

// Thrown by platform helpers (process spawn, file I/O, browser lookup, etc.).
class PlatformError : public std::runtime_error {
public:
    explicit PlatformError(const std::string& msg) : std::runtime_error(msg) {}
};

} // namespace cdpcli
