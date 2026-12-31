// SPDX-License-Identifier: GPL-3.0-or-later
// Keeps what the two PCs say to each other private, with what Windows has built in: a new key pair for every connection
// (ECDH on P-256), from which both work out the same key, and AES-256-GCM, which also notices any change on the way.
// It stops others from reading along. It cannot prove who the other one is: that rests on who was given the code.
#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

using PublicKey = std::array<uint8_t, 64>;
using Bytes = std::vector<uint8_t>;

class Cipher {
public:
    Cipher() = default;
    explicit Cipher(const std::array<uint8_t, 32>& key);
    ~Cipher();
    Cipher(Cipher&& o) noexcept : key_(o.key_) { o.key_ = nullptr; }
    Cipher& operator=(Cipher&& o) noexcept { std::swap(key_, o.key_); return *this; }
    explicit operator bool() const { return key_; }
    // sender and count together must never repeat. head stays readable but cannot be changed either.
    Bytes seal(uint8_t sender, uint64_t count, const Bytes& head, const Bytes& plain) const;   // plain, which must not be empty, and 16 bytes
    std::optional<Bytes> open(uint8_t sender, uint64_t count, const Bytes& head, const uint8_t* sealed, size_t size) const;

private:
    void* key_ = nullptr;
};

class KeyPair {
public:
    KeyPair();
    ~KeyPair();
    KeyPair(const KeyPair&) = delete;
    KeyPair& operator=(const KeyPair&) = delete;
    const PublicKey& open() const { return public_; }
    Cipher agree(const PublicKey& theirs, bool host, uint32_t session) const;   // empty: that was no proper key

private:
    void* key_ = nullptr;
    PublicKey public_{};
};
