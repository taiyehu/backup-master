#pragma once

#include "schedule_store.h"

namespace bm {
class SessionSecret {
public:
    explicit SessionSecret(std::string_view bytes) : value(bytes.begin(), bytes.end()) {}
    ~SessionSecret() noexcept { if (!value.empty()) SecureZeroMemory(value.data(), value.size()); }
    SessionSecret(const SessionSecret&) = delete;
    SessionSecret& operator=(const SessionSecret&) = delete;
    std::string_view get() const { return {value.data(), value.size()}; }
private:
    std::vector<char> value;
};

class CredentialStore {
public:
    explicit CredentialStore(std::string directory) : root(std::move(directory)) {}
    std::string protect(const std::string& id, std::string_view password);
    std::shared_ptr<SessionSecret> read(const ScheduleConfig& config) const;
    void erase(const ScheduleConfig& config) const;
private:
    std::string path(const ScheduleConfig& config) const;
    std::string root;
};
} // namespace bm
