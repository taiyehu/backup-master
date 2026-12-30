#include "aes_cbc_cipher.h"
#include "core/common/error.h"
#include <openssl/kdf.h>
#include <openssl/core_names.h>
#include <openssl/rand.h>
#include <climits>

namespace bm {
namespace {
struct Key {
    unsigned char bytes[32]{};
    ~Key() { OPENSSL_cleanse(bytes, sizeof(bytes)); }
};

void deriveKey(std::string_view password, CipherParameters& parameters, Key& key) {
    std::unique_ptr<EVP_KDF, decltype(&EVP_KDF_free)> kdf(
        EVP_KDF_fetch(nullptr, "PBKDF2", nullptr), EVP_KDF_free);
    std::unique_ptr<EVP_KDF_CTX, decltype(&EVP_KDF_CTX_free)> ctx(
        kdf ? EVP_KDF_CTX_new(kdf.get()) : nullptr, EVP_KDF_CTX_free);
    char digest[] = "SHA256";
    uint64_t iterations = parameters.kdfIterations;
    OSSL_PARAM params[]{
        OSSL_PARAM_construct_utf8_string(OSSL_KDF_PARAM_DIGEST, digest, 0),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_PASSWORD,
                                          const_cast<char*>(password.data()), password.size()),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, parameters.salt.data(), parameters.salt.size()),
        OSSL_PARAM_construct_uint64(OSSL_KDF_PARAM_ITER, &iterations),
        OSSL_PARAM_construct_end()
    };
    if (!ctx || EVP_KDF_derive(ctx.get(), key.bytes, sizeof(key.bytes), params) != 1) {
        throw Error(ErrorCode::INTERNAL, "密钥派生失败");
    }
}
}

AesCbcCipher::AesCbcCipher(CipherMode mode, std::string_view password, CipherParameters& parameters)
    : context(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free), encrypt(mode == CipherMode::ENCRYPT) {
    if (password.empty()) throw Error(ErrorCode::PASSWORD_REQUIRED, "请提供密码");
    if (!parameters.kdfIterations) throw Error(ErrorCode::FORMAT, "密钥派生参数无效");
    if (encrypt && (RAND_bytes(parameters.iv.data(), 16) != 1 || RAND_bytes(parameters.salt.data(), 16) != 1)) {
        throw Error(ErrorCode::INTERNAL, "生成随机参数失败");
    }
    Key key;
    deriveKey(password, parameters, key);
    if (!context || EVP_CipherInit_ex(context.get(), EVP_aes_256_cbc(), nullptr,
                                      key.bytes, parameters.iv.data(), encrypt) != 1) {
        throw Error(ErrorCode::INTERNAL, "初始化加密上下文失败");
    }
}

size_t AesCbcCipher::update(const void* input, size_t size, void* output) {
    if (!context || !output || (!input && size) || size > INT_MAX - 16) {
        throw Error(ErrorCode::INVALID_ARG, "加密流状态或输入无效");
    }
    int n{};
    if (EVP_CipherUpdate(context.get(), static_cast<unsigned char*>(output), &n,
                         static_cast<const unsigned char*>(input), int(size)) != 1) {
        context.reset();
        throw Error(ErrorCode::INTERNAL, "转换分块失败");
    }
    return n;
}

size_t AesCbcCipher::final(void* output) {
    if (!context || !output) throw Error(ErrorCode::INVALID_ARG, "加密流状态无效");
    int n{};
    auto owner = std::move(context);
    if (EVP_CipherFinal_ex(owner.get(), static_cast<unsigned char*>(output), &n) != 1) {
        if (!encrypt) throw Error(ErrorCode::INTEGRITY, "归档解密填充校验失败");
        throw Error(ErrorCode::INTERNAL, "加密收尾失败");
    }
    return n;
}

} // namespace bm
