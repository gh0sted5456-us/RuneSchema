#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#pragma comment(lib, "bcrypt")

// Helpy Save Sync cryptography, on Windows CNG only (no extra libraries):
// SHA-256, HMAC-SHA-256, HKDF-SHA-256, AES-256-GCM, ECDH P-256 and the system RNG.
namespace PS::SaveSync::Crypto {
using Bytes = std::string; // Binary-safe byte string.

namespace Detail {
inline void Check(NTSTATUS status, const char* what) { if (status < 0) throw std::runtime_error(std::string("Save sync crypto failed: ") + what); }
struct Algorithm {
    BCRYPT_ALG_HANDLE Handle{};
    Algorithm(LPCWSTR id, ULONG flags = 0) { Check(BCryptOpenAlgorithmProvider(&Handle, id, nullptr, flags), "open algorithm"); }
    ~Algorithm() { if (Handle) BCryptCloseAlgorithmProvider(Handle, 0); }
    Algorithm(const Algorithm&) = delete; Algorithm& operator=(const Algorithm&) = delete;
};
struct Key {
    BCRYPT_KEY_HANDLE Handle{};
    ~Key() { if (Handle) BCryptDestroyKey(Handle); }
};
inline PUCHAR U(const Bytes& b) { return reinterpret_cast<PUCHAR>(const_cast<char*>(b.data())); }
inline ULONG L(size_t n) { if (n > 0x7fffffff) throw std::runtime_error("Save sync crypto input too large"); return static_cast<ULONG>(n); }
}

inline Bytes Random(size_t n) {
    Bytes out(n, '\0');
    if (n) Detail::Check(BCryptGenRandom(nullptr, Detail::U(out), Detail::L(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG), "random");
    return out;
}
inline Bytes Hash(std::string_view data, std::string_view hmacKey = {}, bool hmac = false) {
    Detail::Algorithm alg(BCRYPT_SHA256_ALGORITHM, hmac ? BCRYPT_ALG_HANDLE_HMAC_FLAG : 0);
    BCRYPT_HASH_HANDLE h{};
    Detail::Check(BCryptCreateHash(alg.Handle, &h, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(hmacKey.data())), Detail::L(hmacKey.size()), 0), "create hash");
    Bytes out(32, '\0');
    const auto status = BCryptHashData(h, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())), Detail::L(data.size()), 0);
    const auto finish = status < 0 ? status : BCryptFinishHash(h, Detail::U(out), 32, 0);
    BCryptDestroyHash(h);
    Detail::Check(finish, "hash");
    return out;
}
inline Bytes Sha256(std::string_view data) { return Hash(data); }
inline Bytes Hmac(std::string_view key, std::string_view data) { return Hash(data, key, true); }
// RFC 5869 HKDF-SHA-256.
inline Bytes Hkdf(std::string_view secret, std::string_view salt, std::string_view info, size_t length = 32) {
    if (length > 255 * 32) throw std::runtime_error("HKDF length too large");
    const auto prk = Hmac(salt.empty() ? std::string_view("\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 32) : salt, secret);
    Bytes out, block;
    for (unsigned char i = 1; out.size() < length; ++i) { block = Hmac(prk, block + std::string(info) + char(i)); out += block; }
    out.resize(length);
    return out;
}
inline bool Equal(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0; for (size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}
inline std::string Hex(std::string_view bytes) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out; out.reserve(bytes.size() * 2);
    for (unsigned char c : bytes) { out += digits[c >> 4]; out += digits[c & 15]; }
    return out;
}
inline Bytes Unhex(std::string_view text) {
    if (text.size() % 2) throw std::runtime_error("Invalid hex");
    const auto value = [](char c) -> int { if (c >= '0' && c <= '9') return c - '0'; if (c >= 'a' && c <= 'f') return c - 'a' + 10; if (c >= 'A' && c <= 'F') return c - 'A' + 10; throw std::runtime_error("Invalid hex"); };
    Bytes out; out.reserve(text.size() / 2);
    for (size_t i = 0; i < text.size(); i += 2) out += char(value(text[i]) * 16 + value(text[i + 1]));
    return out;
}

// AES-256-GCM. Seal returns ciphertext || 16-byte tag. Open throws on any tampering.
inline Bytes Seal(std::string_view key, std::string_view nonce12, std::string_view plain, std::string_view aad = {}) {
    if (key.size() != 32 || nonce12.size() != 12) throw std::runtime_error("AES-GCM needs a 32-byte key and 12-byte nonce");
    Detail::Algorithm alg(BCRYPT_AES_ALGORITHM);
    Detail::Check(BCryptSetProperty(alg.Handle, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)), sizeof(BCRYPT_CHAIN_MODE_GCM), 0), "gcm mode");
    Detail::Key k; Detail::Check(BCryptGenerateSymmetricKey(alg.Handle, &k.Handle, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(key.data())), 32, 0), "key");
    Bytes tag(16, '\0'), out(plain.size(), '\0');
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info; BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = reinterpret_cast<PUCHAR>(const_cast<char*>(nonce12.data())); info.cbNonce = 12;
    info.pbAuthData = reinterpret_cast<PUCHAR>(const_cast<char*>(aad.data())); info.cbAuthData = Detail::L(aad.size());
    info.pbTag = Detail::U(tag); info.cbTag = 16;
    ULONG written = 0; UCHAR none = 0;
    Detail::Check(BCryptEncrypt(k.Handle, plain.empty() ? &none : reinterpret_cast<PUCHAR>(const_cast<char*>(plain.data())), Detail::L(plain.size()), &info, nullptr, 0, out.empty() ? &none : Detail::U(out), Detail::L(out.size()), &written, 0), "encrypt");
    out.resize(written);
    return out + tag;
}
inline Bytes Open(std::string_view key, std::string_view nonce12, std::string_view sealed, std::string_view aad = {}) {
    if (key.size() != 32 || nonce12.size() != 12 || sealed.size() < 16) throw std::runtime_error("Save sync message is malformed");
    Detail::Algorithm alg(BCRYPT_AES_ALGORITHM);
    Detail::Check(BCryptSetProperty(alg.Handle, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)), sizeof(BCRYPT_CHAIN_MODE_GCM), 0), "gcm mode");
    Detail::Key k; Detail::Check(BCryptGenerateSymmetricKey(alg.Handle, &k.Handle, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(key.data())), 32, 0), "key");
    Bytes tag(sealed.substr(sealed.size() - 16)), cipher(sealed.substr(0, sealed.size() - 16)), out(cipher.size(), '\0');
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info; BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = reinterpret_cast<PUCHAR>(const_cast<char*>(nonce12.data())); info.cbNonce = 12;
    info.pbAuthData = reinterpret_cast<PUCHAR>(const_cast<char*>(aad.data())); info.cbAuthData = Detail::L(aad.size());
    info.pbTag = Detail::U(tag); info.cbTag = 16;
    ULONG written = 0; UCHAR none = 0; // CNG rejects null buffers even when the length is zero.
    if (BCryptDecrypt(k.Handle, cipher.empty() ? &none : Detail::U(cipher), Detail::L(cipher.size()), &info, nullptr, 0, out.empty() ? &none : Detail::U(out), Detail::L(out.size()), &written, 0) < 0)
        throw std::runtime_error("Save sync message failed authentication");
    out.resize(written);
    return out;
}

// ECDH P-256. The public key travels as the 64-byte X||Y point.
class Ecdh {
public:
    Ecdh() : m_alg(BCRYPT_ECDH_P256_ALGORITHM) {
        Detail::Check(BCryptGenerateKeyPair(m_alg.Handle, &m_key.Handle, 256, 0), "ecdh generate");
        Detail::Check(BCryptFinalizeKeyPair(m_key.Handle, 0), "ecdh finalize");
    }
    Bytes Public() const {
        ULONG size = 0;
        Detail::Check(BCryptExportKey(m_key.Handle, nullptr, BCRYPT_ECCPUBLIC_BLOB, nullptr, 0, &size, 0), "ecdh export size");
        Bytes blob(size, '\0');
        Detail::Check(BCryptExportKey(m_key.Handle, nullptr, BCRYPT_ECCPUBLIC_BLOB, Detail::U(blob), size, &size, 0), "ecdh export");
        return blob.substr(sizeof(BCRYPT_ECCKEY_BLOB), 64);
    }
    // Raw shared X coordinate (32 bytes), big-endian. Feed it through Hkdf, never use it directly.
    Bytes Shared(std::string_view peerPublic64) const {
        if (peerPublic64.size() != 64) throw std::runtime_error("Invalid peer public key");
        Bytes blob(sizeof(BCRYPT_ECCKEY_BLOB), '\0');
        auto* header = reinterpret_cast<BCRYPT_ECCKEY_BLOB*>(blob.data()); header->dwMagic = BCRYPT_ECDH_PUBLIC_P256_MAGIC; header->cbKey = 32;
        blob += std::string(peerPublic64);
        Detail::Key peer;
        Detail::Check(BCryptImportKeyPair(m_alg.Handle, nullptr, BCRYPT_ECCPUBLIC_BLOB, &peer.Handle, Detail::U(blob), Detail::L(blob.size()), 0), "ecdh import");
        BCRYPT_SECRET_HANDLE secret{};
        Detail::Check(BCryptSecretAgreement(m_key.Handle, peer.Handle, &secret, 0), "ecdh agree");
        ULONG size = 0; Bytes out(32, '\0');
        const auto status = BCryptDeriveKey(secret, BCRYPT_KDF_RAW_SECRET, nullptr, Detail::U(out), 32, &size, 0);
        BCryptDestroySecret(secret);
        Detail::Check(status, "ecdh derive");
        // CNG returns the raw secret little-endian; make it big-endian (the usual X coordinate encoding).
        return Bytes(out.rbegin(), out.rend());
    }
private:
    Detail::Algorithm m_alg;
    Detail::Key m_key;
};

// Protects a secret for this Windows user (DPAPI). Used for paired device keys at rest.
inline Bytes Protect(std::string_view plain, bool unprotect = false);
}

#include <wincrypt.h>
#pragma comment(lib, "crypt32")
inline PS::SaveSync::Crypto::Bytes PS::SaveSync::Crypto::Protect(std::string_view data, bool unprotect) {
    DATA_BLOB in{Detail::L(data.size()), reinterpret_cast<BYTE*>(const_cast<char*>(data.data()))}, out{};
    static const wchar_t* label = L"Helpy Save Sync device keys";
    const BOOL ok = unprotect ? CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)
                              : CryptProtectData(&in, label, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out);
    if (!ok) throw std::runtime_error(unprotect ? "Cannot unlock paired device keys for this Windows user" : "Cannot protect paired device keys");
    Bytes result(reinterpret_cast<char*>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData); LocalFree(out.pbData);
    return result;
}
