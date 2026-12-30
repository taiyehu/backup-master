#include "bkm_format.h"
#include "core/common/path_validator.h"
#include "core/codec/crypto/checksum.h"
#include <cstring>

namespace bm::bkm {
namespace {

// 目标平台 Windows x64 使用小端序。仅复制定宽字段，允许未对齐偏移。
template<class T>
void put(std::string& bytes, size_t offset, const T& value) {
    std::memcpy(bytes.data() + offset, &value, sizeof(T));
}

template<class T>
T get(std::string_view bytes, size_t offset) {
    T value;
    std::memcpy(&value, bytes.data() + offset, sizeof(T));
    return value;
}

void require(bool valid, const char* reason) {
    if (!valid) {
        throw Error(ErrorCode::FORMAT, reason);
    }
}

uint32_t entryCrc(std::string_view bytes) {
    return Crc32::compute(bytes.data() + 30, bytes.size() - 30, Crc32::compute(bytes.data(), 26));
}

void validateEntry(const EntryHeader& h) {
    require(h.pathLen && h.pathLen <= 65535 && h.metaLen <= 65535 && h.extraLen <= 65535,
            "条目字段长度越界");
    require(h.entryType >= EntryType::REGULAR && h.entryType <= EntryType::SOCKET,
            "条目类型无效");
    const bool soft = h.entryType == EntryType::SYMLINK;
    require(soft ? (h.flags <= 3 && h.flags != 2) : !h.flags, "条目标志无效");
    require(h.extraLen == (h.entryType == EntryType::DEVICE ? 9u : 0u), "扩展字段无效");
    if (soft || h.entryType == EntryType::HARDLINK) {
        require(h.dataLen && h.dataLen <= (soft ? 131068u : 65535u), "链接目标长度无效");
    } else if (h.entryType != EntryType::REGULAR) {
        require(!h.dataLen, "非文件条目数据非空");
    }
}

} // namespace

void BkmFormat::validateSubject(const ArchiveEntry& entry, bool first) {
    bool top = entry.path.find('/') == std::string::npos;
    require(first == top && (!top || entry.type == EntryType::DIRECTORY ||
                             entry.type == EntryType::REGULAR), "归档必须只有一个顶层普通文件或目录");
}

void BkmFormat::validateHeader(const ArchiveHeader& h) {
    if (h.formatVersion != 3) {
        throw Error(ErrorCode::UNSUPPORTED, "不支持该归档版本，当前程序仅支持 BKM v3");
    }
    require(!h.reserved1 && !h.reserved2 && h.flags <= 3, "归档保留位非零");
    if (h.compressionAlgo > 3 || h.cipherAlgo > 1) {
        throw Error(ErrorCode::UNSUPPORTED, "未知归档算法");
    }
    bool compressed = (h.flags & 1) != 0;
    bool encrypted = (h.flags & 2) != 0;
    require(compressed == bool(h.compressionAlgo) && compressed == bool(h.chunkSize) &&
            encrypted == bool(h.cipherAlgo), "归档标志不一致");
    if (encrypted) {
        require(h.kdfIterations == 200000 && h.storedSize && h.storedSize % 16 == 0, "加密参数无效");
    } else {
        require(h.cipherHash == decltype(h.cipherHash){} && h.passwordTag == decltype(h.passwordTag){} &&
                h.authTag == decltype(h.authTag){} && !h.kdfIterations && h.iv == decltype(h.iv){} && h.salt == decltype(h.salt){},
                "未加密归档含加密参数");
    }
    require((h.flags || h.plaintextSize == h.storedSize) &&
            h.entryCount <= h.plaintextSize / 31 && h.entryCount != 0,
            "归档条目数或长度无效");
}

std::string BkmFormat::writeHeader(const ArchiveHeader& h) {
    validateHeader(h);
    std::string b(headerSize, 0);
    b.replace(0, 4, "BKMA");
    put(b, 4, h.formatVersion);
    put(b, 6, h.flags);
    put(b, 8, h.compressionAlgo);
    put(b, 9, h.cipherAlgo);
    put(b, 12, h.chunkSize);
    put(b, 16, h.entryCount);
    put(b, 24, h.plaintextSize);
    put(b, 32, h.storedSize);
    put(b, 40, h.iv);
    put(b, 56, h.salt);
    put(b, 72, h.kdfIterations);
    put(b, 80, h.payloadHash);
    put(b, 112, h.cipherHash);
    put(b, 144, h.passwordTag);
    put(b, 176, h.authTag);
    put(b, 208, Crc32::compute(b.data(), 208));
    return b;
}

ArchiveHeader BkmFormat::parseHeader(std::string_view b, uint64_t fileSize) {
    require(b.size() >= 6, "归档文件不完整");
    require(b.substr(0, 4) == "BKMA", "该文件不是有效的 BackupMaster 归档");
    ArchiveHeader h;
    h.formatVersion = get<uint16_t>(b, 4);
    if (h.formatVersion != 3) {
        throw Error(ErrorCode::UNSUPPORTED, "不支持该归档版本，当前程序仅支持 BKM v3");
    }
    require(b.size() == headerSize, "归档文件不完整");
    h.flags = get<uint16_t>(b, 6);
    h.compressionAlgo = get<uint8_t>(b, 8);
    h.cipherAlgo = get<uint8_t>(b, 9);
    h.reserved1 = get<uint16_t>(b, 10);
    h.chunkSize = get<uint32_t>(b, 12);
    h.entryCount = get<uint64_t>(b, 16);
    h.plaintextSize = get<uint64_t>(b, 24);
    h.storedSize = get<uint64_t>(b, 32);
    h.iv = get<decltype(h.iv)>(b, 40);
    h.salt = get<decltype(h.salt)>(b, 56);
    h.kdfIterations = get<uint32_t>(b, 72);
    h.reserved2 = get<uint32_t>(b, 76);
    h.payloadHash = get<decltype(h.payloadHash)>(b, 80);
    h.cipherHash = get<decltype(h.cipherHash)>(b, 112);
    h.passwordTag = get<decltype(h.passwordTag)>(b, 144);
    h.authTag = get<decltype(h.authTag)>(b, 176);
    h.headerCrc32 = get<uint32_t>(b, 208);
    require(h.headerCrc32 == Crc32::compute(b.data(), 208), "归档头已损坏");
    require(fileSize >= headerSize && fileSize - headerSize >= h.storedSize, "归档文件不完整");
    require(fileSize - headerSize == h.storedSize, "归档文件长度异常，存在尾随数据");
    validateHeader(h);
    return h;
}

std::string BkmFormat::writeMetadata(const Metadata& m) {
    require(m.ownerSid.size() <= 65535 && m.groupSid.size() <= 65535 && m.dacl.size() <= 65535 &&
            45 + m.ownerSid.size() + m.groupSid.size() + m.dacl.size() <= 65535, "元数据过长");
    if (!m.ownerSid.empty()) PathValidator::decode(m.ownerSid);
    if (!m.groupSid.empty()) PathValidator::decode(m.groupSid);
    std::string b(45, 0);
    b[0] = 1;
    put(b, 1, m.creationTime);
    put(b, 9, m.lastWriteTime);
    put(b, 17, m.lastAccessTime);
    put(b, 25, m.changeTime);
    put(b, 33, m.attributes);
    put(b, 37, uint16_t(m.ownerSid.size()));
    put(b, 39, uint16_t(m.groupSid.size()));
    put(b, 41, uint32_t(m.dacl.size()));
    b += m.ownerSid;
    b += m.groupSid;
    b.append(m.dacl.begin(), m.dacl.end());
    return b;
}

MetadataRecord BkmFormat::parseMetadata(std::string_view b) {
    require(b.size() >= 45 && b.size() <= 65535 && b[0] == 1, "元数据头无效");
    MetadataRecord m;
    m.creationTime = get<int64_t>(b, 1);
    m.lastWriteTime = get<int64_t>(b, 9);
    m.lastAccessTime = get<int64_t>(b, 17);
    m.changeTime = get<int64_t>(b, 25);
    m.attributes = get<uint32_t>(b, 33);
    m.ownerSidLen = get<uint16_t>(b, 37);
    m.groupSidLen = get<uint16_t>(b, 39);
    m.daclLen = get<uint32_t>(b, 41);
    size_t start = 45u + m.ownerSidLen + m.groupSidLen;
    require(start + m.daclLen == b.size(), "元数据长度不符");
    m.ownerSid = b.substr(45, m.ownerSidLen);
    m.groupSid = b.substr(45 + m.ownerSidLen, m.groupSidLen);
    if (m.ownerSidLen) PathValidator::decode(m.ownerSid);
    if (m.groupSidLen) PathValidator::decode(m.groupSid);
    m.dacl.assign(b.begin() + start, b.end());
    return m;
}

std::string BkmFormat::writeEntryHeader(const ArchiveEntry& e, uint32_t crc) {
    PathValidator::validateRelativePath(e.path);
    auto meta = e.metadata ? writeMetadata(*e.metadata) : std::string{};
    require(e.extra.size() <= 65535, "扩展字段过长");
    EntryHeader h;
    h.entryType = e.type;
    h.flags = uint8_t((e.directoryLink ? 1 : 0) | (e.junction ? 2 : 0));
    h.pathLen = uint32_t(e.path.size());
    h.dataLen = e.dataLen;
    h.metaLen = uint32_t(meta.size());
    h.extraLen = uint32_t(e.extra.size());
    validateEntry(h);
    std::string b(30, 0);
    put(b, 0, h.entryType);
    put(b, 1, h.flags);
    put(b, 2, h.pathLen);
    put(b, 6, h.dataLen);
    put(b, 14, h.metaLen);
    put(b, 18, h.extraLen);
    put(b, 22, crc);
    b += e.path;
    b += meta;
    b.append(e.extra.begin(), e.extra.end());
    put(b, 26, entryCrc(b));
    return b;
}

EntryHeader BkmFormat::parseEntryHeader(std::string_view b) {
    require(b.size() == 30, "条目头长度错误");
    EntryHeader h;
    h.entryType = get<EntryType>(b, 0);
    h.flags = get<uint8_t>(b, 1);
    h.pathLen = get<uint32_t>(b, 2);
    h.dataLen = get<uint64_t>(b, 6);
    h.metaLen = get<uint32_t>(b, 14);
    h.extraLen = get<uint32_t>(b, 18);
    h.dataCrc32 = get<uint32_t>(b, 22);
    h.headerCrc32 = get<uint32_t>(b, 26);
    validateEntry(h);
    return h;
}

ArchiveEntry BkmFormat::parseEntry(std::string_view b, const EntryHeader& h) {
    validateEntry(h);
    require(b.size() == 30u + h.pathLen + h.metaLen + h.extraLen &&
            h.headerCrc32 == entryCrc(b), "条目头长度或 CRC 错误");
    ArchiveEntry e;
    e.type = h.entryType;
    e.directoryLink = (h.flags & 1) != 0;
    e.junction = (h.flags & 2) != 0;
    e.dataLen = h.dataLen;
    e.path = b.substr(30, h.pathLen);
    PathValidator::validateRelativePath(e.path);
    if (h.metaLen) {
        e.metadata = parseMetadata(b.substr(30 + h.pathLen, h.metaLen));
    }
    e.extra.assign(b.end() - h.extraLen, b.end());
    return e;
}

} // namespace bm
