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

inline constexpr std::array<std::size_t, 16> kMsgPerm = {2, 6, 3, 10, 7, 0, 4, 13, 1, 11, 12, 5, 9, 14, 15, 8};

inline void g_round(std::array<std::uint32_t, 16>& v, std::size_t a, std::size_t b, std::size_t c, std::size_t d,
                    std::uint32_t mx, std::uint32_t my) noexcept {
    v[a] = v[a] + v[b] + mx;
    v[d] = std::rotr(v[d] ^ v[a], 16);
    v[c] = v[c] + v[d];
    v[b] = std::rotr(v[b] ^ v[c], 12);
    v[a] = v[a] + v[b] + my;
    v[d] = std::rotr(v[d] ^ v[a], 8);
    v[c] = v[c] + v[d];
    v[b] = std::rotr(v[b] ^ v[c], 7);
}

std::array<std::uint32_t, 8> compress(const std::array<std::uint32_t, 8>& cv,
                                      const std::array<std::uint32_t, 16>& block_words, std::uint64_t counter,
                                      std::uint32_t block_len, std::uint32_t flags) noexcept {
    std::array<std::uint32_t, 16> v = {cv[0],
                                       cv[1],
                                       cv[2],
                                       cv[3],
                                       cv[4],
                                       cv[5],
                                       cv[6],
                                       cv[7],
                                       kBlake3IV[0],
                                       kBlake3IV[1],
                                       kBlake3IV[2],
                                       kBlake3IV[3],
                                       static_cast<std::uint32_t>(counter),
                                       static_cast<std::uint32_t>(counter >> 32),
                                       block_len,
                                       flags};

    std::array<std::uint32_t, 16> m = block_words;
    for (int r = 0; r < 7; ++r) {
        g_round(v, 0, 4, 8, 12, m[0], m[1]);
        g_round(v, 1, 5, 9, 13, m[2], m[3]);
        g_round(v, 2, 6, 10, 14, m[4], m[5]);
        g_round(v, 3, 7, 11, 15, m[6], m[7]);

        g_round(v, 0, 5, 10, 15, m[8], m[9]);
        g_round(v, 1, 6, 11, 12, m[10], m[11]);
        g_round(v, 2, 7, 8, 13, m[12], m[13]);
        g_round(v, 3, 4, 9, 14, m[14], m[15]);

        if (r < 6) {
            std::array<std::uint32_t, 16> m_next{};
            for (std::size_t i = 0; i < 16; ++i) {
                m_next[i] = m[kMsgPerm[i]];
            }
            m = m_next;
        }
    }

    std::array<std::uint32_t, 8> out{};
    for (std::size_t i = 0; i < 8; ++i) {
        out[i] = v[i] ^ v[i + 8];
    }
    return out;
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
        const auto words = words_from_padded_block(chunk.subspan(off, len));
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
    const std::size_t needed = domain_tag_ascii.size() + 1u + 2u + 16u + 8u + 4u;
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
    ptr[off++] = 0x00u;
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
