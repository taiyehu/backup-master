#pragma once

#include "error.h"
#include <cstddef>

namespace bm {

class IByteSink {
public:
    virtual ~IByteSink() = default;
    virtual void write(const void* data, size_t size) = 0;
};

class IByteSource {
public:
    virtual ~IByteSource() = default;
    // 正容量读取时，0 只表示正常结束。错误通过异常报告。
    virtual size_t read(void* buffer, size_t capacity) = 0;

    virtual void rewind() {
        throw Error(ErrorCode::UNSUPPORTED, "数据源不支持回绕");
    }
};

} // namespace bm
