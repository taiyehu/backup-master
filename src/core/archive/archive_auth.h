#pragma once

#include "bkm_records.h"
#include "core/codec/crypto/checksum.h"
#include "core/common/error.h"
#include <openssl/hmac.h>
#include <climits>
#include <string_view>

namespace bm::bkm {

// 与 AES 密钥分开派生。只保留认证所需的密钥，禁止复制。
class ArchiveAuth {
public:
    ArchiveAuth() = default;
    ArchiveAuth(const ArchiveAuth&) = delete;
    ArchiveAuth& operator=(const ArchiveAuth&) = delete;
    ~ArchiveAuth() { OPENSSL_cleanse(key.data(), key.size()); }

    void derive(std::string_view password, const ArchiveHeader& header) {
        std::string salt = "BKM3-auth";
        salt.append(reinterpret_cast<const char*>(header.salt.data()), header.salt.size());
        if (password.size() > INT_MAX || PKCS5_PBKDF2_HMAC(password.data(), int(password.size()),
                reinterpret_cast<const unsigned char*>(salt.data()), int(salt.size()),
                int(header.kdfIterations), EVP_sha256(), int(key.size()), key.data()) != 1) {
            throw Error(ErrorCode::INTERNAL, "认证密钥派生失败");
        }
    }

    Sha256Hasher::Digest passwordTag() const { return tag("BKM3-password"); }

    Sha256Hasher::Digest headerTag(std::string_view bytes) const {
        // 包含密文散列与密码标签，不包含认证标签本身及头部 CRC。
        return tag(bytes.substr(0, 176));
    }

private:
    Sha256Hasher::Digest key{};

    Sha256Hasher::Digest tag(std::string_view data) const {
        Sha256Hasher::Digest result{};
        unsigned int length{};
        if (!HMAC(EVP_sha256(), key.data(), int(key.size()),
                  reinterpret_cast<const unsigned char*>(data.data()), data.size(),
                  result.data(), &length) || length != result.size()) {
            throw Error(ErrorCode::INTERNAL, "归档认证计算失败");
        }
        return result;
    }
};

} // namespace bm::bkm
