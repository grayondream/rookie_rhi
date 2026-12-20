#include "rhi_status_bridge.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace rookie::rhi {
namespace {

struct LastErrorState {
    rhi_status_t code{RHI_OK};
    std::string message{};
};

thread_local LastErrorState g_last_error{};

struct DomainMapping {
    rhi_status_t code;
    std::string_view prefix;
    base::ErrorCode fallback;
};

constexpr DomainMapping kDomainMappings[] = {
    {RHI_ERR_OUT_OF_MEMORY, "out_of_memory", base::ErrorCode::kInternal},
    {RHI_ERR_DEVICE_LOST, "device_lost", base::ErrorCode::kInternal},
    {RHI_ERR_VALIDATION, "validation", base::ErrorCode::kInvalidArgument},
    {RHI_ERR_STALE_HANDLE, "stale_handle", base::ErrorCode::kNotFound},
    {RHI_ERR_NOT_READY, "not_ready", base::ErrorCode::kTimeout},
    {RHI_ERR_BACKEND, "backend", base::ErrorCode::kInternal},
};

const DomainMapping* find_domain(rhi_status_t code) noexcept {
    for (const DomainMapping& mapping : kDomainMappings) {
        if (mapping.code == code) {
            return &mapping;
        }
    }
    return nullptr;
}

bool starts_with(std::string_view text, std::string_view prefix) noexcept {
    return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

}  // namespace

std::string_view domain_prefix(rhi_status_t code) noexcept {
    const DomainMapping* mapping = find_domain(code);
    return mapping != nullptr ? mapping->prefix : std::string_view{};
}

rhi_status_t to_rhi_status(const base::Status& status) {
    if (status.ok()) {
        return RHI_OK;
    }
    // Domain errors are carried through Status with a fixed message prefix.
    for (const DomainMapping& mapping : kDomainMappings) {
        if (starts_with(status.message(), mapping.prefix) &&
            status.message().size() > mapping.prefix.size() &&
            status.message()[mapping.prefix.size()] == ':') {
            return mapping.code;
        }
    }
    const int raw = static_cast<int>(status.code());
    if (raw >= static_cast<int>(RHI_OK) && raw <= static_cast<int>(RHI_ERR_INTERNAL)) {
        return static_cast<rhi_status_t>(raw);
    }
    return RHI_ERR_INTERNAL;
}

base::Status make_status(rhi_status_t code, std::string message) {
    if (code == RHI_OK) {
        return base::Status::success();
    }
    const int raw = static_cast<int>(code);
    if (raw >= static_cast<int>(RHI_OK) && raw <= static_cast<int>(RHI_ERR_INTERNAL)) {
        return base::Status::error(static_cast<base::ErrorCode>(raw), std::move(message));
    }
    const DomainMapping* mapping = find_domain(code);
    if (mapping == nullptr) {
        return base::Status::error(base::ErrorCode::kInternal,
                                   "unknown_status: " + std::move(message));
    }
    std::string prefixed;
    prefixed.reserve(mapping->prefix.size() + 2 + message.size());
    prefixed.append(mapping->prefix);
    prefixed.append(": ");
    prefixed.append(message);
    return base::Status::error(mapping->fallback, std::move(prefixed));
}

void set_last_error(const base::Status& status) {
    if (status.ok()) {
        g_last_error.code = RHI_OK;
        g_last_error.message.clear();
        return;
    }
    g_last_error.code = to_rhi_status(status);
    g_last_error.message = status.message();
}

void set_last_error(rhi_status_t code, std::string message) {
    g_last_error.code = code;
    g_last_error.message = code == RHI_OK ? std::string{} : std::move(message);
}

void clear_last_error() {
    g_last_error.code = RHI_OK;
    g_last_error.message.clear();
}

}  // namespace rookie::rhi

extern "C" rhi_status_t rhi_get_last_error(char* buf, uint32_t buf_size) {
    const rookie::rhi::LastErrorState& state = rookie::rhi::g_last_error;
    if (buf != nullptr && buf_size > 0) {
        const size_t copy_size =
            std::min<size_t>(state.message.size(), static_cast<size_t>(buf_size - 1));
        std::memcpy(buf, state.message.data(), copy_size);
        buf[copy_size] = '\0';
    }
    return state.code;
}
