#pragma once

#include "core/common/entry_type.h"
#include "core/codec/codec.h"
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace bm {

class CancelToken;
class ProgressReporter;
class IByteSource;

struct Metadata {
    int64_t creationTime{}, lastWriteTime{}, lastAccessTime{}, changeTime{};
    uint32_t attributes{};
    std::string ownerSid, groupSid;
    std::vector<uint8_t> dacl;
};

struct ArchiveEntry {
    std::string path;
    EntryType type = EntryType::REGULAR;
    uint64_t dataLen{};
    std::optional<Metadata> metadata;
    std::optional<std::string> linkTarget;
    bool directoryLink{};
    bool junction{};
    std::vector<uint8_t> extra;
};

struct ArchiveInfo {
    std::string format;
    uint16_t version{};
    CompressionAlgo compression{};
    CipherAlgo cipher{};
    uint64_t entryCount{};
};

struct ScanResult {
    uint64_t entryCount{};
    uint64_t plaintextSize{};
};

class ArchiveWriter {
public:
    virtual ~ArchiveWriter() = default;
    // 借用数据源，仅普通文件需要提供可回绕的输入。
    virtual void writeEntry(const ArchiveEntry& entry, IByteSource* dataSource,
                            const CancelToken& cancel) = 0;
    virtual void finish(const CancelToken& cancel) = 0;
    virtual void abort() noexcept = 0;
};

class ArchiveReader {
public:
    using OnEntry = std::function<void(const ArchiveEntry&, uint64_t)>;
    virtual ~ArchiveReader() = default;
    virtual ArchiveInfo info() const = 0;
    virtual ScanResult scan(ProgressReporter& progress, const CancelToken& cancel,
                            OnEntry onEntry = {}) = 0;
    virtual std::optional<ArchiveEntry> nextEntry() = 0;
    virtual size_t readEntryData(void* buffer, size_t capacity) = 0;
    virtual void skipEntryData() = 0;
    virtual void finish() = 0;
};

} // namespace bm
