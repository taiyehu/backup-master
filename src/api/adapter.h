#pragma once

#include <backup/core.h>
#include "core/task/progress.h"
#include <windows.h>
#include <cstddef>
#include <cstring>
#include <memory>
#include <new>
#include <type_traits>

struct bm_cancel {
    bm::CancelToken token;
};

namespace bm::api {

// 可扩展结构按字段复制，不能读写调用方仅提供一部分的字段。
template<class Struct>
bool hasField(const Struct* value, size_t offset, size_t width) noexcept {
    static_assert(std::is_standard_layout_v<Struct> && offsetof(Struct, struct_size) == 0);
    return value && offset <= sizeof(Struct) && width <= sizeof(Struct) - offset &&
           value->struct_size >= sizeof(uint32_t) &&
           offset <= value->struct_size && width <= value->struct_size - offset;
}

template<class T, class Struct>
T readField(const Struct* value, size_t offset, T fallback) noexcept {
    static_assert(std::is_trivially_copyable_v<T>);
    if (hasField(value, offset, sizeof(T))) {
        std::memcpy(&fallback, reinterpret_cast<const char*>(value) + offset, sizeof(T));
    }
    return fallback;
}

template<class Struct, class T>
bool writeField(Struct* value, size_t offset, const T& field) noexcept {
    static_assert(std::is_trivially_copyable_v<T>);
    if (offset < sizeof(uint32_t) || !hasField(value, offset, sizeof(T))) {
        return false;
    }
    std::memcpy(reinterpret_cast<char*>(value) + offset, &field, sizeof(T));
    return true;
}

using ResultBlock = std::unique_ptr<void, decltype(&bm_free)>;

// 仅在交付给调用方时 release，构造中途失败自动回收整块结果。
inline ResultBlock allocateResult(size_t size) {
    void* result = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size);
    if (!result) {
        throw std::bad_alloc();
    }
    return ResultBlock(result, &bm_free);
}

inline size_t appendUtf8(char* out, size_t capacity, std::string_view text) noexcept {
    if (!capacity) {
        return 0;
    }
    size_t count = text.size();
    if (count >= capacity) {
        count = capacity - 1;
        while (count && (static_cast<unsigned char>(text[count]) & 0xc0) == 0x80) {
            --count;
        }
    }
    if (count) {
        std::memcpy(out, text.data(), count);
    }
    out[count] = '\0';
    return count;
}

inline int32_t setError(bm_error* out, int32_t code, std::string_view reason,
                        std::string_view object = {}) noexcept {
    if (out) {
        out->code = code;
        auto used = appendUtf8(out->message, sizeof(out->message), reason);
        if (!object.empty() && used + 3 < sizeof(out->message)) {
            used += appendUtf8(out->message + used, sizeof(out->message) - used, "：");
            appendUtf8(out->message + used, sizeof(out->message) - used, object);
        }
    }
    return code;
}

inline int32_t translateException(bm_error* out, std::exception_ptr exception) noexcept {
    try {
        if (exception) {
            std::rethrow_exception(exception);
        }
    } catch (const Error& error) {
        if (error.code() == ErrorCode::PASSWORD) {
            return setError(out, BM_ERR_PASSWORD, "密码错误或归档已损坏");
        }
        return setError(out, static_cast<int32_t>(error.code()), error.what(), error.object());
    } catch (const std::bad_alloc&) {
        return setError(out, BM_ERR_INTERNAL, "内存分配失败");
    } catch (...) {
        // 未知异常的 what() 可能包含敏感参数。
    }
    return setError(out, BM_ERR_INTERNAL, "内部错误");
}

template<class Action>
int32_t invoke(bm_error* out, Action&& action) noexcept {
    try {
        action();
        return setError(out, BM_OK, {});
    } catch (...) {
        return translateException(out, std::current_exception());
    }
}

inline ProgressReporter makeProgress(bm_progress_fn callback, void* userData) {
    if (!callback) {
        return ProgressReporter{};
    }
    return ProgressReporter([=](Phase phase, uint64_t current, uint64_t total,
                                std::string_view path) {
        bm_progress info{};
        info.phase = static_cast<int32_t>(phase);
        info.processed_bytes = current;
        info.total_bytes = total;
        appendUtf8(info.current_path, sizeof(info.current_path), path);
        callback(&info, userData);
    });
}

} // namespace bm::api
