#include "file_stream.h"
#include <algorithm>

namespace bm {
namespace {

DWORD blockSize(size_t requested) {
    return static_cast<DWORD>(std::min<size_t>(requested, 1024 * 1024));
}

} // namespace

size_t FileByteSource::read(void* buffer, size_t capacity) {
    if (!capacity) {
        return 0;
    }
    if (!buffer) {
        throw Error(ErrorCode::INVALID_ARG, "读取缓冲区为空", path_);
    }
    DWORD count{};
    if (!ReadFile(inputHandle, buffer, blockSize(capacity), &count, nullptr)) {
        fileError(path_, "读取文件", GetLastError());
    }
    return count;
}

void FileByteSource::rewind() {
    if (!SetFilePointerEx(inputHandle, {}, nullptr, FILE_BEGIN)) {
        fileError(path_, "回到文件起点", GetLastError());
    }
}

void FileByteSink::write(const void* data, size_t size) {
    auto bytes = static_cast<const uint8_t*>(data);
    if (!bytes && size) {
        throw Error(ErrorCode::INVALID_ARG, "写入缓冲区为空", path_);
    }
    while (size) {
        DWORD count{};
        if (!WriteFile(outputHandle, bytes, blockSize(size), &count, nullptr)) {
            fileError(path_, "写入文件", GetLastError());
        }
        if (!count) {
            throw Error(ErrorCode::IO, "写入文件未取得进展", path_);
        }
        bytes += count;
        size -= count;
    }
}

void FileByteSink::flush() {
    if (!FlushFileBuffers(outputHandle)) {
        fileError(path_, "刷新文件", GetLastError());
    }
}

} // namespace bm
