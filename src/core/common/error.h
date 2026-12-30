#pragma once

#include <cstdint>
#include <exception>
#include <string>
#include <utility>

namespace bm {

enum class ErrorCode : std::int32_t {
    OK = 0,
    INVALID_ARG = 1,
    NOT_FOUND = 2,
    IO = 3,
    FORMAT = 4,
    PASSWORD = 5,
    INTEGRITY = 6,
    CONFLICT = 7,
    UNSUPPORTED = 8,
    CANCELLED = 9,
    BUSY = 10,
    FILTER_EMPTY = 11,
    INTERNAL = 12,
    PASSWORD_REQUIRED = 13,
};

class Error final : public std::exception {
public:
    Error(ErrorCode code, std::string message, std::string object = {})
        : code_(code), message_(std::move(message)), object_(std::move(object)) {}

    ErrorCode code() const noexcept { return code_; }
    const char* what() const noexcept override { return message_.c_str(); }
    const std::string& object() const noexcept { return object_; }

private:
    ErrorCode code_;
    std::string message_;
    std::string object_;
};

} // namespace bm
