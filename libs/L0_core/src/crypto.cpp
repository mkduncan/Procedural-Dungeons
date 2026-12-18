#include "islwe/core/crypto.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

namespace islwe {

namespace {

inline constexpr std::array<std::uint32_t, 8> kBlake3IV = {
    0x6A09E667u, 0xBB67AE85u, 0x3C6EF372u, 0xA54FF53Au, 0x510E527Fu, 0x9B05688Cu, 0x1F83D9ABu, 0x5BE0CD19u,
};

inline constexpr std::uint32_t kFlagChunkStart = 1u;
inline constexpr std::uint32_t kFlagChunkEnd = 2u;
inline constexpr std::uint32_t kFlagParent = 4u;
inline constexpr std::uint32_t kFlagRoot = 8u;
inline constexpr std::uint32_t kFlagKeyedHash = 16u;
inline constexpr std::uint32_t kFlagDeriveKeyContext = 32u;
inline constexpr std::uint32_t kFlagDeriveKeyMaterial = 64u;

inline constexpr std::size_t kBlockLen = 64;
inline constexpr std::size_t kChunkLen = 1024;

inline void g_scalar(std::uint32_t& a, std::uint32_t& b, std::uint32_t& c, std::uint32_t& d, std::uint32_t mx,
                     std::uint32_t my) noexcept {
    a = a + b + mx;
    d = std::rotr(d ^ a, 16);
    c = c + d;
    b = std::rotr(b ^ c, 12);
    a = a + b + my;
    d = std::rotr(d ^ a, 8);
    c = c + d;
    b = std::rotr(b ^ c, 7);
}

#define ISLWE_B3_ROUND(s0, s1, s2, s3, s4, s5, s6, s7, s8, s9, s10, s11, s12, s13, s14, s15)                           \
    do {                                                                                                               \
        g_scalar(v0, v4, v8, v12, m[s0], m[s1]);                                                                       \
        g_scalar(v1, v5, v9, v13, m[s2], m[s3]);                                                                       \
        g_scalar(v2, v6, v10, v14, m[s4], m[s5]);                                                                      \
        g_scalar(v3, v7, v11, v15, m[s6], m[s7]);                                                                      \
        g_scalar(v0, v5, v10, v15, m[s8], m[s9]);                                                                      \
        g_scalar(v1, v6, v11, v12, m[s10], m[s11]);                                                                    \
        g_scalar(v2, v7, v8, v13, m[s12], m[s13]);                                                                     \
        g_scalar(v3, v4, v9, v14, m[s14], m[s15]);                                                                     \
    } while (false)

inline std::array<std::uint32_t, 8> compress(const std::array<std::uint32_t, 8>& cv,
                                             const std::array<std::uint32_t, 16>& m, std::uint64_t counter,
                                             std::uint32_t block_len, std::uint32_t flags) noexcept {
    std::uint32_t v0 = cv[0];
    std::uint32_t v1 = cv[1];
    std::uint32_t v2 = cv[2];
    std::uint32_t v3 = cv[3];
    std::uint32_t v4 = cv[4];
    std::uint32_t v5 = cv[5];
    std::uint32_t v6 = cv[6];
    std::uint32_t v7 = cv[7];
    std::uint32_t v8 = kBlake3IV[0];
    std::uint32_t v9 = kBlake3IV[1];
    std::uint32_t v10 = kBlake3IV[2];
    std::uint32_t v11 = kBlake3IV[3];
    std::uint32_t v12 = static_cast<std::uint32_t>(counter);
    std::uint32_t v13 = static_cast<std::uint32_t>(counter >> 32);
    std::uint32_t v14 = block_len;
    std::uint32_t v15 = flags;

    ISLWE_B3_ROUND(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
    ISLWE_B3_ROUND(2, 6, 3, 10, 7, 0, 4, 13, 1, 11, 12, 5, 9, 14, 15, 8);
    ISLWE_B3_ROUND(3, 4, 10, 12, 13, 2, 7, 14, 6, 5, 9, 0, 11, 15, 8, 1);
    ISLWE_B3_ROUND(10, 7, 12, 9, 14, 3, 13, 15, 4, 0, 11, 2, 5, 8, 1, 6);
    ISLWE_B3_ROUND(12, 13, 9, 11, 15, 10, 14, 8, 7, 2, 5, 3, 0, 1, 6, 4);
    ISLWE_B3_ROUND(9, 14, 11, 5, 8, 12, 15, 1, 13, 3, 0, 10, 2, 6, 4, 7);
    ISLWE_B3_ROUND(11, 15, 5, 0, 1, 9, 8, 6, 14, 10, 2, 12, 3, 4, 7, 13);

    return {v0 ^ v8, v1 ^ v9, v2 ^ v10, v3 ^ v11, v4 ^ v12, v5 ^ v13, v6 ^ v14, v7 ^ v15};
}
#undef ISLWE_B3_ROUND

inline std::array<std::uint32_t, 16> words_from_full_block(const std::uint8_t* ptr) noexcept {
    std::array<std::uint32_t, 16> words{};
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(words.data(), ptr, kBlockLen);
    } else {
        for (std::size_t i = 0; i < 16u; ++i) {
            words[i] = decode_u32_le(ptr + i * 4u);
        }
    }
    return words;
}

std::array<std::uint32_t, 16> words_from_padded_block(std::span<const std::uint8_t> block) noexcept {
    std::uint8_t padded[kBlockLen]{};
    if (!block.empty()) {
        std::memcpy(padded, block.data(), std::min<std::size_t>(block.size(), kBlockLen));
    }
    std::array<std::uint32_t, 16> words{};
    for (std::size_t i = 0; i < 16; ++i) {
        words[i] = decode_u32_le(padded + i * 4);
    }
    return words;
}

std::array<std::uint32_t, 8> hash_chunk(const std::array<std::uint32_t, 8>& key_words,
                                        std::span<const std::uint8_t> chunk, std::uint64_t chunk_counter,
                                        std::uint32_t base_flags, bool is_root_single_chunk) noexcept {
    std::array<std::uint32_t, 8> cv = key_words;
    if (chunk.empty()) {
        std::array<std::uint32_t, 16> zero_words{};
        std::uint32_t fl = base_flags | kFlagChunkStart | kFlagChunkEnd;
        if (is_root_single_chunk) fl |= kFlagRoot;
        return compress(cv, zero_words, chunk_counter, 0u, fl);
    }

    const std::size_t num_blocks = (chunk.size() + kBlockLen - 1) / kBlockLen;
    for (std::size_t b = 0; b < num_blocks; ++b) {
        const std::size_t off = b * kBlockLen;
        const std::size_t len = std::min<std::size_t>(kBlockLen, chunk.size() - off);
        const auto words = (len == kBlockLen) ? words_from_full_block(chunk.data() + off)
                                              : words_from_padded_block(chunk.subspan(off, len));
        std::uint32_t fl = base_flags;
        if (b == 0) fl |= kFlagChunkStart;
        if (b + 1 == num_blocks) {
            fl |= kFlagChunkEnd;
            if (is_root_single_chunk) fl |= kFlagRoot;
        }
        cv = compress(cv, words, chunk_counter, static_cast<std::uint32_t>(len), fl);
    }
    return cv;
}

std::array<std::uint32_t, 8> compress_parent(const std::array<std::uint32_t, 8>& key_words,
                                             const std::array<std::uint32_t, 8>& left_cv,
                                             const std::array<std::uint32_t, 8>& right_cv, std::uint32_t base_flags,
                                             bool is_root) noexcept {
    std::array<std::uint32_t, 16> words{};
    for (std::size_t i = 0; i < 8; ++i) {
        words[i] = left_cv[i];
        words[i + 8] = right_cv[i];
    }
    std::uint32_t fl = base_flags | kFlagParent;
    if (is_root) fl |= kFlagRoot;
    return compress(key_words, words, 0ull, 64u, fl);
}

std::array<std::uint32_t, 8> blake3_core_words(const std::array<std::uint32_t, 8>& key_words,
                                               std::span<const std::uint8_t> data, std::uint32_t base_flags) noexcept {
    if (data.size() <= kChunkLen) {
        return hash_chunk(key_words, data, 0ull, base_flags, true);
    }

    const std::size_t num_chunks = (data.size() + kChunkLen - 1) / kChunkLen;
    std::array<std::array<std::uint32_t, 8>, 64> stack{};
    std::size_t stack_len = 0;

    for (std::size_t c = 0; c < num_chunks; ++c) {
        const std::size_t off = c * kChunkLen;
        const std::size_t len = std::min<std::size_t>(kChunkLen, data.size() - off);
        auto cv = hash_chunk(key_words, data.subspan(off, len), static_cast<std::uint64_t>(c), base_flags, false);

        if (c + 1 < num_chunks) {
            std::uint64_t total = static_cast<std::uint64_t>(c + 1);
            while ((total & 1ull) == 0ull) {
                const auto left_cv = stack[--stack_len];
                cv = compress_parent(key_words, left_cv, cv, base_flags, false);
                total >>= 1;
            }
            stack[stack_len++] = cv;
        } else {
            // Final chunk: merge remaining stack entries right-to-left
            while (stack_len > 0) {
                const auto left_cv = stack[--stack_len];
                const bool is_root = (stack_len == 0);
                cv = compress_parent(key_words, left_cv, cv, base_flags, is_root);
            }
            return cv;
        }
    }
    return {};
}

Blake3Hash words_to_hash(const std::array<std::uint32_t, 8>& w) noexcept {
    Blake3Hash out{};
    for (std::size_t i = 0; i < 8; ++i) {
        encode_u32_le(out.data() + i * 4, w[i]);
    }
    return out;
}

} // namespace

Blake3Hash blake3_hash(std::span<const std::uint8_t> data) noexcept {
    return words_to_hash(blake3_core_words(kBlake3IV, data, 0u));
}

Blake3Hash blake3_hash(std::string_view text) noexcept {
    return blake3_hash(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

Blake3Hash blake3_keyed_hash(const std::array<std::uint8_t, 32>& key32, std::span<const std::uint8_t> data) noexcept {
    std::array<std::uint32_t, 8> key_words{};
    for (std::size_t i = 0; i < 8; ++i) {
        key_words[i] = decode_u32_le(key32.data() + i * 4);
    }
    return words_to_hash(blake3_core_words(key_words, data, kFlagKeyedHash));
}

Blake3Hash blake3_derive_key(std::string_view context_ascii, std::span<const std::uint8_t> key_material) noexcept {
    const auto ctx_words =
        blake3_core_words(kBlake3IV,
                          std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(context_ascii.data()),
                                                        context_ascii.size()),
                          kFlagDeriveKeyContext);
    return words_to_hash(blake3_core_words(ctx_words, key_material, kFlagDeriveKeyMaterial));
}

WorldKey derive_world_key(const Seed128& master_seed) noexcept {
    return blake3_derive_key("ISLWE/MASTER-SEED-KEY/v1", master_seed);
}

namespace {

PhiloxStream stream_from_digest(const Blake3Hash& d) noexcept {
    PhiloxStream s{};
    s.key[0] = decode_u32_le(d.data() + 0);
    s.key[1] = decode_u32_le(d.data() + 4);
    s.counter[0] = decode_u32_le(d.data() + 8);
    s.counter[1] = decode_u32_le(d.data() + 12);
    s.counter[2] = decode_u32_le(d.data() + 16);
    s.counter[3] = decode_u32_le(d.data() + 20);
    return s;
}

template <typename OrdInt, void (*EncodeOrd)(std::uint8_t*, OrdInt)>
PhiloxStream derive_philox_stream_impl(const WorldKey& world_key, std::string_view domain_tag_ascii,
                                       std::span<const std::uint8_t> scope_bytes, OrdInt sample_ordinal) noexcept {
    std::uint8_t stack_buf[512];
    const std::size_t needed = domain_tag_ascii.size() + 1 + scope_bytes.size() + sizeof(OrdInt);
    std::unique_ptr<std::uint8_t[]> heap_buf;
    std::uint8_t* ptr = stack_buf;
    if (needed > sizeof(stack_buf)) {
        heap_buf.reset(new (std::nothrow) std::uint8_t[needed]);
        if (heap_buf) {
            ptr = heap_buf.get();
        } else {
            return PhiloxStream{};
        }
    }
    std::size_t off = 0;
    if (!domain_tag_ascii.empty()) {
        std::memcpy(ptr + off, domain_tag_ascii.data(), domain_tag_ascii.size());
        off += domain_tag_ascii.size();
    }
    ptr[off++] = 0x00u;
    if (!scope_bytes.empty()) {
        std::memcpy(ptr + off, scope_bytes.data(), scope_bytes.size());
        off += scope_bytes.size();
    }
    EncodeOrd(ptr + off, sample_ordinal);
    return stream_from_digest(blake3_keyed_hash(world_key, std::span<const std::uint8_t>(ptr, needed)));
}

Blake3Hash compute_stable_id_v3_digest(const WorldKey& world_key, std::string_view domain_tag_ascii,
                                       std::uint16_t kind_u16, std::span<const std::uint8_t, 16> scope_16b,
                                       std::uint64_t ordinal, std::uint32_t collision_ordinal) noexcept {
    std::uint8_t stack_buf[256];
    const std::size_t needed = domain_tag_ascii.size() + 2u + 16u + 8u + 4u;
    std::unique_ptr<std::uint8_t[]> heap_buf;
    std::uint8_t* ptr = stack_buf;
    if (needed > sizeof(stack_buf)) {
        heap_buf.reset(new (std::nothrow) std::uint8_t[needed]);
        if (!heap_buf) return Blake3Hash{};
        ptr = heap_buf.get();
    }
    std::size_t off = 0;
    if (!domain_tag_ascii.empty()) {
        std::memcpy(ptr + off, domain_tag_ascii.data(), domain_tag_ascii.size());
        off += domain_tag_ascii.size();
    }
    encode_u16_le(ptr + off, kind_u16);
    off += 2u;
    std::memcpy(ptr + off, scope_16b.data(), 16u);
    off += 16u;
    encode_u64_le(ptr + off, ordinal);
    off += 8u;
    encode_u32_le(ptr + off, collision_ordinal);
    return blake3_keyed_hash(world_key, std::span<const std::uint8_t>(ptr, needed));
}

StableId id_from_digest_prefix(const Blake3Hash& d) noexcept {
    StableId id{};
    id.hi = decode_u64_le(d.data() + 0);
    id.lo = decode_u64_le(d.data() + 8);
    if (id.is_null()) id.lo = 1ull;
    return id;
}

} // namespace

PhiloxStream derive_philox_stream(const WorldKey& world_key, std::string_view domain_tag_ascii,
                                  std::span<const std::uint8_t> scope_bytes, std::uint64_t sample_ordinal) noexcept {
    return derive_philox_stream_impl<std::uint64_t, &encode_u64_le>(world_key, domain_tag_ascii, scope_bytes,
                                                                    sample_ordinal);
}

PhiloxStream derive_philox_stream_v2(const WorldKey& world_key, std::string_view domain_tag_ascii,
                                     std::span<const std::uint8_t> scope_bytes, std::uint32_t sample_ordinal) noexcept {
    return derive_philox_stream_impl<std::uint32_t, &encode_u32_le>(world_key, domain_tag_ascii, scope_bytes,
                                                                    sample_ordinal);
}

StableId derive_stable_id(const WorldKey& world_key, std::string_view domain_tag_ascii,
                          std::span<const std::uint8_t> scope_bytes, std::uint64_t ordinal) noexcept {
    const auto stream = derive_philox_stream(world_key, domain_tag_ascii, scope_bytes, ordinal);
    const auto w = philox4x32_10(stream.counter, stream.key);
    StableId id{};
    id.hi = (static_cast<std::uint64_t>(w[0]) << 32) | static_cast<std::uint64_t>(w[1]);
    id.lo = (static_cast<std::uint64_t>(w[2]) << 32) | static_cast<std::uint64_t>(w[3]);
    if (id.is_null()) id.lo = 1ull;
    return id;
}

StableId derive_stable_id_v2(const WorldKey& world_key, std::string_view domain_tag_ascii,
                             std::span<const std::uint8_t> scope_bytes, std::uint32_t ordinal) noexcept {
    const auto stream = derive_philox_stream_v2(world_key, domain_tag_ascii, scope_bytes, ordinal);
    const auto w = philox4x32_10(stream.counter, stream.key);
    StableId id{};
    id.hi = (static_cast<std::uint64_t>(w[0]) << 32) | static_cast<std::uint64_t>(w[1]);
    id.lo = (static_cast<std::uint64_t>(w[2]) << 32) | static_cast<std::uint64_t>(w[3]);
    if (id.is_null()) id.lo = 1ull;
    return id;
}

const Blake3Hash* StableIdRegistry::find_digest(StableId id) const noexcept {
    const auto it = digests_.find(id);
    return (it == digests_.end()) ? nullptr : &it->second;
}

bool StableIdRegistry::insert_known_digest_for_test(StableId id, const Blake3Hash& digest) {
    if (id.is_null()) return false;
    auto [it, inserted] = digests_.emplace(id, digest);
    (void)it;
    return inserted;
}

StableId StableIdRegistry::derive_and_register(const WorldKey& world_key, std::string_view domain_tag_ascii,
                                               std::uint16_t kind_u16, std::span<const std::uint8_t, 16> scope_16b,
                                               std::uint64_t ordinal) {
    std::uint32_t collision_ordinal = 0u;
    for (;;) {
        const Blake3Hash full_digest =
            compute_stable_id_v3_digest(world_key, domain_tag_ascii, kind_u16, scope_16b, ordinal, collision_ordinal);
        const StableId id = id_from_digest_prefix(full_digest);
        const auto it = digests_.find(id);
        if (it == digests_.end()) {
            digests_.emplace(id, full_digest);
            return id;
        }
        if (it->second == full_digest) {
            return id;
        }
        if (collision_ordinal == UINT32_MAX) {
            return id;
        }
        ++collision_ordinal;
    }
}

StableId derive_stable_id_v3(const WorldKey& world_key, std::string_view domain_tag_ascii, std::uint16_t kind_u16,
                             std::span<const std::uint8_t, 16> scope_16b, std::uint64_t ordinal,
                             StableIdRegistry* registry) {
    if (registry) {
        return registry->derive_and_register(world_key, domain_tag_ascii, kind_u16, scope_16b, ordinal);
    }
    const Blake3Hash full_digest =
        compute_stable_id_v3_digest(world_key, domain_tag_ascii, kind_u16, scope_16b, ordinal, 0u);
    return id_from_digest_prefix(full_digest);
}

} // namespace islwe
