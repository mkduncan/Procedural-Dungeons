#pragma once

#include "islwe/core/spatial.hpp"
#include "islwe/core/types.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

// How a save writes numbers of creatures and things (§16.1.3 item 6): each in one way only, so that a reader can refuse
// everything else. A type has one list of its members for both directions, so none is written and not read.
namespace islwe::world::numbers {

constexpr std::int64_t kFarthestMm = 1LL << 40;

// Writes numbers in groups of seven bits, the lowest first. A signed one is doubled, and turned over if it is negative.
class Writer {
public:
    static constexpr bool kReads = false;
    std::vector<std::uint8_t> bytes;

    void count(std::uint64_t v) {
        for (; v >= 0x80u; v >>= 7)
            bytes.push_back(static_cast<std::uint8_t>(v | 0x80u));
        bytes.push_back(static_cast<std::uint8_t>(v));
    }
    void whole(std::int64_t v) { count((static_cast<std::uint64_t>(v) << 1) ^ static_cast<std::uint64_t>(v >> 63)); }

    void small(std::uint8_t v) { bytes.push_back(v); }
    void number(std::uint32_t v) { count(v); }
    void number(std::int32_t v) { whole(v); }
    void number(std::int64_t v) { whole(v); }
    void real(float v) {
        const auto b = std::bit_cast<std::uint32_t>(v);
        for (unsigned shift = 0; shift < 32u; shift += 8u)
            bytes.push_back(static_cast<std::uint8_t>(b >> shift));
    }
    void text(const std::string& s) {
        count(s.size());
        bytes.insert(bytes.end(), s.begin(), s.end());
    }
    void vector(const Vec3Mm& v) {
        whole(v.x);
        whole(v.y);
        whole(v.z);
    }
    void place(const Vec3Mm& v, const Vec3Mm& from) { vector({v.x - from.x, v.y - from.y, v.z - from.z}); }
    void chunk(ChunkCoord3D c, ChunkCoord3D from) { vector({c.x - from.x, c.y - from.y, c.z - from.z}); }

    // The marks of the next eight members stand in a byte in front of them.
    void begin() noexcept { marks_ = 8u; }
    void mark(bool set) {
        if (marks_ == 8u) {
            marks_at_ = bytes.size();
            marks_ = 0u;
            small(0);
        }
        if (set) bytes[marks_at_] = static_cast<std::uint8_t>(bytes[marks_at_] | (1u << marks_));
        ++marks_;
    }
    void end() noexcept {}

private:
    std::size_t marks_at_{0};
    unsigned marks_{8u};
};

class Reader {
public:
    static constexpr bool kReads = true;
    explicit Reader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    [[nodiscard]] const char* wrong() const noexcept { return wrong_; }
    [[nodiscard]] bool good() const noexcept { return wrong_ == nullptr; }
    [[nodiscard]] std::size_t left() const noexcept { return bytes_.size() - at_; }
    void refuse(const char* why) noexcept {
        if (wrong_ == nullptr) wrong_ = why;
    }

    std::uint64_t count(std::uint64_t most, const char* why) {
        std::uint64_t v = 0;
        for (unsigned shift = 0; good(); shift += 7u) {
            if (left() == 0u) {
                refuse("it ends too early");
                break;
            }
            const std::uint8_t b = bytes_[at_++];
            const std::uint64_t part = b & 0x7Fu;
            if (shift == 63u && part > 1u) refuse("a number is too long");
            v |= part << shift;
            if ((b & 0x80u) != 0u) {
                if (shift == 63u) refuse("a number is too long");
                continue;
            }
            if (b == 0u && shift != 0u) refuse("a number has zeros in front of it");
            if (v > most) refuse(why);
            break;
        }
        return good() ? v : 0u;
    }
    // Of things that take `bytes_each` bytes or more
    std::size_t count_of(std::uint64_t most, std::size_t bytes_each, const char* why) {
        return static_cast<std::size_t>(count(std::min<std::uint64_t>(most, left() / bytes_each), why));
    }
    std::int64_t whole(std::int64_t farthest, const char* why) {
        const std::uint64_t v = count(std::numeric_limits<std::uint64_t>::max(), why);
        const auto n = static_cast<std::int64_t>((v >> 1) ^ (~(v & 1u) + 1u));
        if (n > farthest || n < -farthest) refuse(why);
        return good() ? n : 0;
    }

    void small(std::uint8_t& v) { v = left() > 0u ? bytes_[at_++] : (refuse("it ends too early"), std::uint8_t{0}); }
    void number(std::uint32_t& v) {
        v = static_cast<std::uint32_t>(count(std::numeric_limits<std::uint32_t>::max(), "a number is too large"));
    }
    void number(std::int32_t& v) {
        v = static_cast<std::int32_t>(whole(std::numeric_limits<std::int32_t>::max(), "a number is too large"));
    }
    void number(std::int64_t& v) { v = whole(1LL << 62, "a number is too large"); }
    void real(float& v) {
        std::uint32_t b = 0;
        for (unsigned shift = 0; shift < 32u; shift += 8u) {
            std::uint8_t part = 0;
            small(part);
            b |= std::uint32_t{part} << shift;
        }
        v = std::bit_cast<float>(b);
        if (!std::isfinite(v)) {
            refuse("a measure is no number");
            v = 0.0f;
        }
    }
    void text(std::string& s) {
        const auto part = this->part(count(1'000u, "a text is too long"));
        s.assign(part.begin(), part.end());
    }
    std::span<const std::uint8_t> part(std::uint64_t n) {
        if (n > left()) refuse("it ends too early");
        const auto part = bytes_.subspan(at_, good() ? static_cast<std::size_t>(n) : 0u);
        at_ += part.size();
        return part;
    }
    void vector(Vec3Mm& v) {
        v.x = whole(kFarthestMm, "a place is too far away");
        v.y = whole(kFarthestMm, "a place is too far away");
        v.z = whole(kFarthestMm, "a place is too far away");
    }
    void place(Vec3Mm& v, const Vec3Mm& from) {
        vector(v);
        v = {v.x + from.x, v.y + from.y, v.z + from.z};
    }
    void chunk(ChunkCoord3D& c, ChunkCoord3D from) {
        constexpr std::int64_t kFarthest = 1LL << 40;
        constexpr const char* kFar = "a room is too far away";
        c.x = from.x + whole(2 * kFarthest, kFar);
        c.y = from.y + whole(2 * kFarthest, kFar);
        c.z = from.z + whole(2 * kFarthest, kFar);
        for (const std::int64_t v : {c.x, c.y, c.z})
            if (v > kFarthest || v < -kFarthest) refuse(kFar);
        if (!good()) c = {};
    }

    void begin() noexcept {
        marks_ = 8u;
        marked_ = 0u;
    }
    [[nodiscard]] bool mark() {
        if (marks_ == 8u) {
            small(marked_);
            marks_ = 0u;
        }
        return ((unsigned{marked_} >> marks_++) & 1u) != 0u;
    }
    void end() {
        if ((unsigned{marked_} >> marks_) != 0u) refuse("an unknown mark is set");
    }

private:
    std::span<const std::uint8_t> bytes_;
    std::size_t at_{0};
    const char* wrong_{nullptr};
    std::uint8_t marked_{0};
    unsigned marks_{8u};
};

[[nodiscard]] constexpr bool same(float a, float b) noexcept {
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}
template <typename V> [[nodiscard]] constexpr bool same(const V& a, const V& b) {
    return a == b;
}

// A member with its usual value takes only a mark.
template <typename Io, typename V, typename Usual, typename Rest>
void member(Io& io, V& v, const Usual& usual, Rest rest) {
    if constexpr (Io::kReads) {
        v = usual;
        if (!io.mark()) return;
        rest(v);
        if (same(v, usual)) io.refuse("a usual value is written out");
    } else {
        io.mark(!same(v, usual));
        if (!same(v, usual)) rest(v);
    }
}

template <typename Io, typename Flag> void flag(Io& io, Flag& f) {
    if constexpr (Io::kReads)
        f = io.mark();
    else
        io.mark(f);
}

} // namespace islwe::world::numbers
