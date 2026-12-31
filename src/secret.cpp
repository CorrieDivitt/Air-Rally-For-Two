// SPDX-License-Identifier: GPL-3.0-or-later
#include "secret.h"

#include <windows.h>
#include <bcrypt.h>

#include <cstring>

#define DONE(x) BCRYPT_SUCCESS(x)

Cipher::Cipher(const std::array<uint8_t, 32>& key) {
    BCRYPT_KEY_HANDLE k = nullptr;
    if (DONE(BCryptGenerateSymmetricKey(BCRYPT_AES_GCM_ALG_HANDLE, &k, nullptr, 0, const_cast<PUCHAR>(key.data()), 32, 0))) key_ = k;
}
Cipher::~Cipher() { if (key_) BCryptDestroyKey(key_); }

static void nonce(uint8_t (&n)[12], uint8_t sender, uint64_t count) {
    std::memset(n, 0, sizeof n);
    n[0] = sender;
    std::memcpy(n + 4, &count, 8);
}

Bytes Cipher::seal(uint8_t sender, uint64_t count, const Bytes& head, const Bytes& plain) const {
    uint8_t n[12];
    nonce(n, sender, count);
    Bytes out(plain.size() + 16);
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = n; info.cbNonce = sizeof n;
    info.pbAuthData = const_cast<PUCHAR>(head.data()); info.cbAuthData = static_cast<ULONG>(head.size());
    info.pbTag = out.data() + plain.size(); info.cbTag = 16;
    ULONG done = 0;
    if (!key_ || plain.empty() || !DONE(BCryptEncrypt(key_, const_cast<PUCHAR>(plain.data()), static_cast<ULONG>(plain.size()), &info, nullptr, 0, out.data(), static_cast<ULONG>(plain.size()), &done, 0))) return {};
    return out;
}

std::optional<Bytes> Cipher::open(uint8_t sender, uint64_t count, const Bytes& head, const uint8_t* sealed, size_t size) const {
    if (!key_ || size < 17) return std::nullopt;   // Windows does not check an empty message at all
    uint8_t n[12];
    nonce(n, sender, count);
    Bytes out(size - 16);
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = n; info.cbNonce = sizeof n;
    info.pbAuthData = const_cast<PUCHAR>(head.data()); info.cbAuthData = static_cast<ULONG>(head.size());
    info.pbTag = const_cast<PUCHAR>(sealed + size - 16); info.cbTag = 16;
    ULONG done = 0;
    if (!DONE(BCryptDecrypt(key_, const_cast<PUCHAR>(sealed), static_cast<ULONG>(size - 16), &info, nullptr, 0, out.data(), static_cast<ULONG>(out.size()), &done, 0))) return std::nullopt;
    return out;
}

KeyPair::KeyPair() {
    BCRYPT_KEY_HANDLE k = nullptr;
    if (!DONE(BCryptGenerateKeyPair(BCRYPT_ECDH_P256_ALG_HANDLE, &k, 256, 0))) return;
    key_ = k;
    uint8_t blob[sizeof(BCRYPT_ECCKEY_BLOB) + 64];
    ULONG got = 0;
    if (DONE(BCryptFinalizeKeyPair(k, 0)) && DONE(BCryptExportKey(k, nullptr, BCRYPT_ECCPUBLIC_BLOB, blob, sizeof blob, &got, 0)) && got == sizeof blob)
        std::memcpy(public_.data(), blob + sizeof(BCRYPT_ECCKEY_BLOB), 64);
}
KeyPair::~KeyPair() { if (key_) BCryptDestroyKey(key_); }

Cipher KeyPair::agree(const PublicKey& theirs, bool host, uint32_t session) const {
    uint8_t blob[sizeof(BCRYPT_ECCKEY_BLOB) + 64];
    const BCRYPT_ECCKEY_BLOB head{BCRYPT_ECDH_PUBLIC_P256_MAGIC, 32};
    std::memcpy(blob, &head, sizeof head);
    std::memcpy(blob + sizeof head, theirs.data(), 64);
    BCRYPT_KEY_HANDLE other = nullptr;
    BCRYPT_SECRET_HANDLE secret = nullptr;
    std::array<uint8_t, 32> key{};
    bool good = false;
    if (key_ && theirs != public_ && DONE(BCryptImportKeyPair(BCRYPT_ECDH_P256_ALG_HANDLE, nullptr, BCRYPT_ECCPUBLIC_BLOB, &other, blob, sizeof blob, 0)) &&
        DONE(BCryptSecretAgreement(key_, other, &secret, 0))) {
        Bytes with(132);   // both public keys, the host's first, and the session
        std::memcpy(with.data(), host ? public_.data() : theirs.data(), 64);
        std::memcpy(with.data() + 64, host ? theirs.data() : public_.data(), 64);
        std::memcpy(with.data() + 128, &session, 4);
        wchar_t sha[] = BCRYPT_SHA256_ALGORITHM;
        BCryptBuffer parts[] = {{sizeof sha, KDF_HASH_ALGORITHM, sha}, {static_cast<ULONG>(with.size()), KDF_SECRET_APPEND, with.data()}};
        BCryptBufferDesc list{BCRYPTBUFFER_VERSION, 2, parts};
        ULONG got = 0;
        good = DONE(BCryptDeriveKey(secret, BCRYPT_KDF_HASH, &list, key.data(), 32, &got, 0)) && got == 32;
    }
    if (secret) BCryptDestroySecret(secret);
    if (other) BCryptDestroyKey(other);
    Cipher c = good ? Cipher(key) : Cipher();
    SecureZeroMemory(key.data(), key.size());
    return c;
}
