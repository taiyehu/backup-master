#pragma once

#include "core/common/byte_stream.h"
#include "core/filesystem/file_system_adapter.h"

namespace bm {

// 端点借用句柄，由调用方维持有效期，以便复用同一句柄回填或重新读取。
class FileByteSource final : public IByteSource {
public:
    FileByteSource(FileHandle& file, std::string path)
        : inputHandle(file.get()), path_(std::move(path)) {}

    size_t read(void* buffer, size_t capacity) override;
    void rewind() override;

private:
    HANDLE inputHandle;
    std::string path_;
};

class FileByteSink final : public IByteSink {
public:
    FileByteSink(FileHandle& file, std::string path)
        : outputHandle(file.get()), path_(std::move(path)) {}

    void write(const void* data, size_t size) override;
    void flush();

private:
    HANDLE outputHandle;
    std::string path_;
};

} // namespace bm
