#include "archive_factory.h"
#include "core/codec/stream/cipher_stream.h"
#include "core/codec/stream/compression_stream.h"
#include "bkm_format.h"
#include "stream/file_stream.h"
#include "core/common/path_validator.h"
#include "core/codec/crypto/checksum.h"
#include "core/task/progress.h"
#include <algorithm>

namespace bm {
using namespace bkm;

class BkmArchiveReader final : public ArchiveReader {
public:
    BkmArchiveReader(FileHandle& file, std::string path, std::string_view password)
        : name(std::move(path)), input(file, name) {
        input.rewind();
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file.get(), &size)) fileError(name, "获取归档长度", GetLastError());
        std::array<char, 128> bytes{};
        readExact(bytes.data(), bytes.size());
        header = BkmFormat::parseHeader({bytes.data(), bytes.size()}, size.QuadPart);
        if (header.flags & 2) {
            CipherParameters parameters{header.iv, header.salt, header.kdfIterations};
            auto cipher = CodecFactory::createCipher(CipherAlgo::AES_256_CBC, CipherMode::DECRYPT,
                                                      password, parameters);
            decryption = std::make_unique<DecryptSource>(input, std::move(cipher));
            payload = decryption.get();
        }
        if (header.flags & 1) {
            decompression = std::make_unique<DecompressSource>(*payload, CompressionAlgo(header.compressionAlgo),
                                                               header.chunkSize, header.plaintextSize);
            payload = decompression.get();
        }
    }

    ArchiveInfo info() const override {
        return {"BKM", header.formatVersion, CompressionAlgo(header.compressionAlgo),
                decryption ? CipherAlgo::AES_256_CBC : CipherAlgo::NONE, header.entryCount};
    }

    std::optional<ArchiveEntry> nextEntry() override {
        ensureActive();
        skipEntryData();
        if (count == header.entryCount) return {};
        try {
            std::string bytes(30, 0);
            consume(bytes.data(), 30);
            auto h = BkmFormat::parseEntryHeader(bytes);
            size_t variable = h.pathLen + h.metaLen + h.extraLen;
            bytes.resize(30 + variable);
            consume(bytes.data() + 30, variable);
            auto e = BkmFormat::parseEntry(bytes, h);
            current = e.path;
            paths.insert(current, e.type == EntryType::DIRECTORY);
            if (h.dataLen > header.plaintextSize - processed) {
                throw Error(ErrorCode::FORMAT, "条目数据长度越界", current);
            }
            remaining = h.dataLen;
            expected = h.dataCrc32;
            crc = 0;
            if (!remaining) checkCrc();
            if (e.type == EntryType::SYMLINK || e.type == EntryType::HARDLINK) {
                auto& target = e.linkTarget.emplace(size_t(remaining), 0);
                readEntryData(target.data(), target.size());
                if (e.type == EntryType::HARDLINK) {
                    PathValidator::validateRelativePath(target);
                } else {
                    PathValidator::decode(target);
                }
            }
            ++count;
            return e;
        } catch (const Error& error) {
            ended = true;
            if (decryption && !count && (error.code() == ErrorCode::FORMAT ||
                                         error.code() == ErrorCode::INTEGRITY)) {
                throw Error(ErrorCode::PASSWORD, "密码错误或归档已损坏");
            }
            if (!error.object().empty()) throw;
            throw Error(error.code(), error.what(), name + " 第 " + std::to_string(count + 1) + " 项");
        }
    }

    size_t readEntryData(void* data, size_t capacity) override {
        ensureActive();
        auto size = std::min<uint64_t>(remaining, capacity);
        if (size) {
            try {
                consume(data, size);
                remaining -= size;
                crc = Crc32::compute(data, size, crc);
                if (!remaining) checkCrc();
            } catch (...) {
                ended = true;
                throw;
            }
        }
        return size;
    }

    void skipEntryData() override {
        while (readEntryData(buffer.data(), buffer.size())) {}
    }

    void finish() override {
        ensureActive();
        ended = true;
        char tail;
        if (remaining || count != header.entryCount || processed != header.plaintextSize ||
            payload->read(&tail, 1)) {
            throw Error(ErrorCode::FORMAT, "条目数或逻辑长度不符", name);
        }
        if (!Sha256Hasher::equals(header.payloadHash, hasher.final())) {
            throw Error(ErrorCode::INTEGRITY, "归档负载 SHA-256 不符", name);
        }
    }

    ScanResult scan(ProgressReporter& progress, const CancelToken& cancel, OnEntry callback) override {
        ensureActive();
        if (count) throw Error(ErrorCode::INVALID_ARG, "扫描必须从首条开始", name);
        try {
            cancel.check();
            progress.report(Phase::VERIFY, 0, header.plaintextSize, {});
            for (;;) {
                cancel.check();
                auto e = nextEntry();
                if (!e) break;
                if (!remaining) progress.report(Phase::VERIFY, processed, header.plaintextSize, current);
                while (remaining) {
                    cancel.check();
                    readEntryData(buffer.data(), buffer.size());
                    progress.report(Phase::VERIFY, processed, header.plaintextSize, current);
                }
                cancel.check();
                if (callback) callback(*e, count - 1);
            }
            finish();
            progress.report(Phase::VERIFY, processed, processed, {}, true);
            cancel.check();
            return {count, processed};
        } catch (...) {
            ended = true;
            throw;
        }
    }

private:
    void ensureActive() const {
        if (ended) throw Error(ErrorCode::INVALID_ARG, "归档读取已结束", name);
    }

    void checkCrc() const {
        if (crc != expected) throw Error(ErrorCode::INTEGRITY, "条目数据 CRC 不符", current);
    }

    void readExact(char* data, size_t size) {
        while (size) {
            auto n = payload->read(data, size);
            if (!n) throw Error(ErrorCode::FORMAT, "归档截断", name);
            data += n;
            size -= n;
        }
    }

    void consume(void* data, size_t size) {
        if (size > header.plaintextSize - processed) {
            throw Error(ErrorCode::FORMAT, "负载长度越界");
        }
        readExact(static_cast<char*>(data), size);
        hasher.update(data, size);
        processed += size;
    }

    std::string name, current;
    FileByteSource input;
    std::unique_ptr<DecryptSource> decryption;
    std::unique_ptr<DecompressSource> decompression;
    IByteSource* payload = &input;
    ArchiveHeader header;
    PathValidator paths;
    Sha256Hasher hasher;
    uint64_t count{}, processed{}, remaining{};
    uint32_t crc{}, expected{};
    bool ended{};
    std::vector<char> buffer = std::vector<char>(65536);
};

std::unique_ptr<ArchiveReader> ArchiveFactory::createReader(FileHandle& file, std::string_view password,
                                                           std::string path) const {
    try {
        return std::make_unique<BkmArchiveReader>(file, path, password);
    } catch (const Error& e) {
        if (!e.object().empty()) throw;
        throw Error(e.code(), e.what(), std::move(path));
    }
}

} // namespace bm
