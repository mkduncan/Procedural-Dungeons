#include "islwe/math/predicates.hpp"

namespace islwe::math {

namespace {

inline bool int256_is_neg(const Int256& a) noexcept {
    return (a.limb[3] >> 63) != 0;
}

inline Int256 int256_mul_u(const Int256& a, const Int256& b) noexcept {
    Int256 r{};
    for (std::size_t i = 0; i < 4u; ++i) {
        std::uint64_t carry = 0;
        for (std::size_t j = 0; i + j < 4u; ++j) {
            const WideInt128 p = wide_mul_u64(a.limb[i], b.limb[j]);
            const std::uint64_t s1 = r.limb[i + j] + p.lo;
            const std::uint64_t c1 = (s1 < r.limb[i + j]) ? 1ull : 0ull;
            const std::uint64_t s2 = s1 + carry;
            const std::uint64_t c2 = (s2 < s1) ? 1ull : 0ull;
            r.limb[i + j] = s2;
            carry = p.hi + c1 + c2;
        }
    }
    return r;
}

} // namespace

Int256 int256_from_i64(std::int64_t v) noexcept {
    const std::uint64_t fill = (v < 0) ? ~0ull : 0ull;
    return Int256{{static_cast<std::uint64_t>(v), fill, fill, fill}};
}

Int256 int256_from_wide(WideInt128 v) noexcept {
    const std::uint64_t fill = wide_is_neg(v) ? ~0ull : 0ull;
    return Int256{{v.lo, v.hi, fill, fill}};
}

Int256 int256_add(const Int256& a, const Int256& b) noexcept {
    Int256 r{};
    std::uint64_t carry = 0;
    for (std::size_t i = 0; i < 4u; ++i) {
        const std::uint64_t s1 = a.limb[i] + b.limb[i];
        const std::uint64_t c1 = (s1 < a.limb[i]) ? 1ull : 0ull;
        const std::uint64_t s2 = s1 + carry;
        const std::uint64_t c2 = (s2 < s1) ? 1ull : 0ull;
        r.limb[i] = s2;
        carry = c1 + c2;
    }
    return r;
}

Int256 int256_neg(const Int256& a) noexcept {
    Int256 inv{{~a.limb[0], ~a.limb[1], ~a.limb[2], ~a.limb[3]}};
    return int256_add(inv, Int256{{1ull, 0ull, 0ull, 0ull}});
}

Int256 int256_sub(const Int256& a, const Int256& b) noexcept {
    Int256 r{};
    std::uint64_t borrow = 0;
    for (std::size_t i = 0; i < 4u; ++i) {
        const std::uint64_t d1 = a.limb[i] - b.limb[i];
        const std::uint64_t br1 = (a.limb[i] < b.limb[i]) ? 1ull : 0ull;
        const std::uint64_t d2 = d1 - borrow;
        const std::uint64_t br2 = (d1 < borrow) ? 1ull : 0ull;
        r.limb[i] = d2;
        borrow = br1 + br2;
    }
    return r;
}

Int256 int256_mul(const Int256& a, const Int256& b) noexcept {
    const bool neg = int256_is_neg(a) != int256_is_neg(b);
    const Int256 ua = int256_is_neg(a) ? int256_neg(a) : a;
    const Int256 ub = int256_is_neg(b) ? int256_neg(b) : b;
    const Int256 prod = int256_mul_u(ua, ub);
    return neg ? int256_neg(prod) : prod;
}

int int256_sign(const Int256& a) noexcept {
    if ((a.limb[0] | a.limb[1] | a.limb[2] | a.limb[3]) == 0ull) return 0;
    return int256_is_neg(a) ? -1 : 1;
}

int orient2d_mm(std::int64_t ax, std::int64_t ay, std::int64_t bx, std::int64_t by, std::int64_t cx,
                std::int64_t cy) noexcept {
    // Widen differences to 128-bit before multiplying to remain immune even to INT64_MIN/MAX
    const Int256 bax = int256_sub(int256_from_i64(bx), int256_from_i64(ax));
    const Int256 bay = int256_sub(int256_from_i64(by), int256_from_i64(ay));
    const Int256 cax = int256_sub(int256_from_i64(cx), int256_from_i64(ax));
    const Int256 cay = int256_sub(int256_from_i64(cy), int256_from_i64(ay));
    const Int256 det = int256_sub(int256_mul(bax, cay), int256_mul(bay, cax));
    return int256_sign(det);
}

int orient3d_mm(Vec3Mm a, Vec3Mm b, Vec3Mm c, Vec3Mm d) noexcept {
    const Int256 bx = int256_sub(int256_from_i64(b.x), int256_from_i64(a.x));
    const Int256 by = int256_sub(int256_from_i64(b.y), int256_from_i64(a.y));
    const Int256 bz = int256_sub(int256_from_i64(b.z), int256_from_i64(a.z));

    const Int256 cx = int256_sub(int256_from_i64(c.x), int256_from_i64(a.x));
    const Int256 cy = int256_sub(int256_from_i64(c.y), int256_from_i64(a.y));
    const Int256 cz = int256_sub(int256_from_i64(c.z), int256_from_i64(a.z));

    const Int256 dx = int256_sub(int256_from_i64(d.x), int256_from_i64(a.x));
    const Int256 dy = int256_sub(int256_from_i64(d.y), int256_from_i64(a.y));
    const Int256 dz = int256_sub(int256_from_i64(d.z), int256_from_i64(a.z));

    const Int256 m00 = int256_sub(int256_mul(cy, dz), int256_mul(cz, dy));
    const Int256 m01 = int256_sub(int256_mul(cx, dz), int256_mul(cz, dx));
    const Int256 m02 = int256_sub(int256_mul(cx, dy), int256_mul(cy, dx));

    const Int256 t0 = int256_mul(bx, m00);
    const Int256 t1 = int256_mul(by, m01);
    const Int256 t2 = int256_mul(bz, m02);

    const Int256 det = int256_add(int256_sub(t0, t1), t2);
    return int256_sign(det);
}

} // namespace islwe::math
