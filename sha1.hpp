// sha1.hpp
// ---------------------------------------------------------------------------
// A tiny, self-contained SHA-1 implementation.
//
// WHY THIS FILE EXISTS:
//   Git identifies every object (blob/tree/commit) by the SHA-1 hash of its
//   content. That hash IS the object's address on disk. So we need a way to
//   turn a string of bytes into a 40-character hex hash. Rather than depend on
//   OpenSSL (which may not be installed), we implement SHA-1 ourselves.
//
//   You do NOT need to understand the bit-twiddling below. Treat it as a black
//   box: give it a std::string of bytes, get back a 40-char hex string.
//
// You are not expected to defend this in an interview line-by-line; just say
// "I used a standard SHA-1 routine to content-address objects like Git does."
// ---------------------------------------------------------------------------
#pragma once
#include <string>
#include <cstdint>
#include <sstream>
#include <iomanip>
#include <vector>

namespace sha1detail {

// Rotate a 32-bit value left by 'bits' positions (circular shift).
inline uint32_t rotl(uint32_t value, uint32_t bits) {
    return (value << bits) | (value >> (32 - bits));
}

} // namespace sha1detail

// Compute the SHA-1 hash of the input bytes and return it as a 40-char hex string.
inline std::string sha1_hex(const std::string& input) {
    using namespace sha1detail;

    // SHA-1 uses five 32-bit "registers" seeded with these constants.
    uint32_t h0 = 0x67452301;
    uint32_t h1 = 0xEFCDAB89;
    uint32_t h2 = 0x98BADCFE;
    uint32_t h3 = 0x10325476;
    uint32_t h4 = 0xC3D2E1F0;

    // ---- Pre-processing: pad the message ----
    // We copy the input into a mutable byte buffer, then append a single '1' bit
    // (the byte 0x80), pad with zero bytes, and finally append the original
    // length in bits as a 64-bit big-endian integer.
    std::vector<uint8_t> msg(input.begin(), input.end());
    uint64_t originalBitLen = static_cast<uint64_t>(msg.size()) * 8;

    msg.push_back(0x80); // append the '1' bit followed by seven '0' bits
    while (msg.size() % 64 != 56) {
        msg.push_back(0x00); // pad with zeros until length ≡ 56 (mod 64)
    }
    // Append original length as 8 bytes, big-endian.
    for (int i = 7; i >= 0; --i) {
        msg.push_back(static_cast<uint8_t>((originalBitLen >> (i * 8)) & 0xFF));
    }

    // ---- Process the message in successive 512-bit (64-byte) chunks ----
    for (size_t chunk = 0; chunk < msg.size(); chunk += 64) {
        uint32_t w[80];

        // Break the 64-byte chunk into sixteen 32-bit big-endian words.
        for (int i = 0; i < 16; ++i) {
            w[i] = (msg[chunk + i * 4]     << 24) |
                   (msg[chunk + i * 4 + 1] << 16) |
                   (msg[chunk + i * 4 + 2] << 8)  |
                   (msg[chunk + i * 4 + 3]);
        }
        // Extend the sixteen words into eighty words.
        for (int i = 16; i < 80; ++i) {
            w[i] = rotl(w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16], 1);
        }

        // Initialize working variables with current hash value.
        uint32_t a = h0, b = h1, c = h2, d = h3, e = h4;

        // Main loop: 80 rounds.
        for (int i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20)      { f = (b & c) | ((~b) & d);        k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d;                   k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else             { f = b ^ c ^ d;                   k = 0xCA62C1D6; }

            uint32_t temp = rotl(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rotl(b, 30);
            b = a;
            a = temp;
        }

        // Add this chunk's result back into the running hash.
        h0 += a; h1 += b; h2 += c; h3 += d; h4 += e;
    }

    // ---- Produce the final 40-character hex string ----
    std::ostringstream result;
    result << std::hex << std::setfill('0');
    for (uint32_t part : {h0, h1, h2, h3, h4}) {
        result << std::setw(8) << part;
    }
    return result.str();
}
