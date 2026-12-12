#include "islwe/math/predicates.hpp"

#include <algorithm>
#include <array>
#include <numeric>

namespace islwe::math {

namespace {

constexpr std::int64_t kMaxBinary64FilterAbs = 50'000'000'000'000LL; // 5e13 mm -> diffs <= 1e14 mm < 2^53

[[nodiscard]] constexpr bool in_binary64_filter_range(Vec3Mm p) noexcept {
    return p.x >= -kMaxBinary64FilterAbs && p.x <= kMaxBinary64FilterAbs && p.y >= -kMaxBinary64FilterAbs &&
           p.y <= kMaxBinary64FilterAbs && p.z >= -kMaxBinary64FilterAbs && p.z <= kMaxBinary64FilterAbs;
}

[[nodiscard]] constexpr double abs_binary64(double v) noexcept {
    return (v < 0.0) ? -v : v;
}

// Exact 8-limb (512-bit) signed two's-complement integer for exact lifted 3D insphere determinants
struct Int512 {
    std::array<std::uint64_t, 8> limb{};
};

[[nodiscard]] constexpr bool int512_is_neg(const Int512& a) noexcept {
    return (a.limb[7] >> 63) != 0ull;
}

[[nodiscard]] constexpr Int512 int512_from_i64(std::int64_t v) noexcept {
    const std::uint64_t fill = (v < 0) ? ~0ull : 0ull;
    return Int512{{static_cast<std::uint64_t>(v), fill, fill, fill, fill, fill, fill, fill}};
}

[[nodiscard]] constexpr Int512 int512_add(const Int512& a, const Int512& b) noexcept {
    Int512 r{};
    std::uint64_t carry = 0ull;
    for (std::size_t i = 0u; i < 8u; ++i) {
        const std::uint64_t s1 = a.limb[i] + b.limb[i];
        const std::uint64_t c1 = (s1 < a.limb[i]) ? 1ull : 0ull;
        const std::uint64_t s2 = s1 + carry;
        const std::uint64_t c2 = (s2 < s1) ? 1ull : 0ull;
        r.limb[i] = s2;
        carry = c1 + c2;
    }
    return r;
}

[[nodiscard]] constexpr Int512 int512_neg(const Int512& a) noexcept {
    const Int512 inv{{~a.limb[0], ~a.limb[1], ~a.limb[2], ~a.limb[3], ~a.limb[4], ~a.limb[5], ~a.limb[6], ~a.limb[7]}};
    return int512_add(inv, Int512{{1ull, 0ull, 0ull, 0ull, 0ull, 0ull, 0ull, 0ull}});
}

[[nodiscard]] constexpr Int512 int512_sub(const Int512& a, const Int512& b) noexcept {
    Int512 r{};
    std::uint64_t borrow = 0ull;
    for (std::size_t i = 0u; i < 8u; ++i) {
        const std::uint64_t d1 = a.limb[i] - b.limb[i];
        const std::uint64_t br1 = (a.limb[i] < b.limb[i]) ? 1ull : 0ull;
        const std::uint64_t d2 = d1 - borrow;
        const std::uint64_t br2 = (d1 < borrow) ? 1ull : 0ull;
        r.limb[i] = d2;
        borrow = br1 + br2;
    }
    return r;
}

[[nodiscard]] constexpr Int512 int512_mul_u(const Int512& a, const Int512& b) noexcept {
    Int512 r{};
    for (std::size_t i = 0u; i < 8u; ++i) {
        std::uint64_t carry = 0ull;
        for (std::size_t j = 0u; i + j < 8u; ++j) {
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

[[nodiscard]] constexpr Int512 int512_mul(const Int512& a, const Int512& b) noexcept {
    const bool neg = int512_is_neg(a) != int512_is_neg(b);
    const Int512 ua = int512_is_neg(a) ? int512_neg(a) : a;
    const Int512 ub = int512_is_neg(b) ? int512_neg(b) : b;
    const Int512 prod = int512_mul_u(ua, ub);
    return neg ? int512_neg(prod) : prod;
}

[[nodiscard]] constexpr int int512_sign(const Int512& a) noexcept {
    std::uint64_t any = 0ull;
    for (std::size_t i = 0u; i < 8u; ++i)
        any |= a.limb[i];
    if (any == 0ull) return 0;
    return int512_is_neg(a) ? -1 : 1;
}

[[nodiscard]] Int512 det3x3(const Int512 m[3][3]) noexcept {
    const Int512 c0 = int512_sub(int512_mul(m[1][1], m[2][2]), int512_mul(m[1][2], m[2][1]));
    const Int512 c1 = int512_sub(int512_mul(m[1][0], m[2][2]), int512_mul(m[1][2], m[2][0]));
    const Int512 c2 = int512_sub(int512_mul(m[1][0], m[2][1]), int512_mul(m[1][1], m[2][0]));
    return int512_add(int512_sub(int512_mul(m[0][0], c0), int512_mul(m[0][1], c1)), int512_mul(m[0][2], c2));
}

[[nodiscard]] Int512 det4x4(const Int512 m[4][4]) noexcept {
    Int512 sum{};
    for (std::size_t col = 0u; col < 4u; ++col) {
        Int512 sub[3][3]{};
        for (std::size_t r = 1u; r < 4u; ++r) {
            std::size_t sc = 0u;
            for (std::size_t c = 0u; c < 4u; ++c) {
                if (c != col) sub[r - 1u][sc++] = m[r][c];
            }
        }
        const Int512 term = int512_mul(m[0][col], det3x3(sub));
        sum = ((col & 1u) == 0u) ? int512_add(sum, term) : int512_sub(sum, term);
    }
    return sum;
}

template <std::size_t N>
[[nodiscard]] Int512 det_submatrix(const Int512 m[N][N], const std::array<std::size_t, N>& rem_rows,
                                   const std::array<std::size_t, N>& rem_cols, std::size_t rem_k) noexcept {
    if (rem_k == 1u) return m[rem_rows[0]][rem_cols[0]];
    if (rem_k == 2u) {
        const Int512 a = m[rem_rows[0]][rem_cols[0]], b = m[rem_rows[0]][rem_cols[1]];
        const Int512 c = m[rem_rows[1]][rem_cols[0]], d = m[rem_rows[1]][rem_cols[1]];
        return int512_sub(int512_mul(a, d), int512_mul(b, c));
    }
    if (rem_k == 3u) {
        Int512 s[3][3]{};
        for (std::size_t i = 0u; i < 3u; ++i)
            for (std::size_t j = 0u; j < 3u; ++j)
                s[i][j] = m[rem_rows[i]][rem_cols[j]];
        return det3x3(s);
    }
    if (rem_k == 4u) {
        Int512 s[4][4]{};
        for (std::size_t i = 0u; i < 4u; ++i)
            for (std::size_t j = 0u; j < 4u; ++j)
                s[i][j] = m[rem_rows[i]][rem_cols[j]];
        return det4x4(s);
    }
    return Int512{};
}

template <std::size_t N> [[nodiscard]] int permutation_parity(const std::array<std::size_t, N>& arr) noexcept {
    std::size_t inv = 0u;
    for (std::size_t i = 0u; i < N; ++i) {
        for (std::size_t j = i + 1u; j < N; ++j) {
            if (arr[i] > arr[j]) ++inv;
        }
    }
    return ((inv & 1u) == 0u) ? 1 : -1;
}

// Evaluates exact Edelsbrunner-Mücke SoS determinant sign on rows[0..N-1] sorted by ascending StableId.
// Column 0 is homogeneous 1; columns 1..N-1 are perturbed with epsilon^{2^(B*r + (c-1))}.
template <std::size_t N> [[nodiscard]] int sos_det_sorted(const Int512 m[N][N]) noexcept {
    constexpr std::size_t kB = N - 1u;
    constexpr std::size_t kTotalBits = kB * kB;
    constexpr std::uint32_t kMaxMask = 1u << kTotalBits;
    for (std::uint32_t mask = 1u; mask < kMaxMask; ++mask) {
        std::array<std::size_t, N> sel_row{};
        std::array<std::size_t, N> sel_col{};
        std::size_t k = 0u;
        std::uint32_t used_rows = 0u;
        std::uint32_t used_cols = 0u;
        bool valid = true;
        for (std::size_t r = 0u; r < kB && valid; ++r) {
            for (std::size_t c0 = 0u; c0 < kB; ++c0) {
                if (((mask >> (r * kB + c0)) & 1u) != 0u) {
                    const std::uint32_t rb = 1u << r;
                    const std::uint32_t cb = 1u << (c0 + 1u);
                    if ((used_rows & rb) != 0u || (used_cols & cb) != 0u) {
                        valid = false;
                        break;
                    }
                    used_rows |= rb;
                    used_cols |= cb;
                    sel_row[k] = r;
                    sel_col[k] = c0 + 1u;
                    ++k;
                }
            }
        }
        if (!valid || k == 0u) continue;

        std::array<std::size_t, N> full_rows{};
        std::array<std::size_t, N> full_cols{};
        std::array<std::size_t, N> rem_rows{};
        std::array<std::size_t, N> rem_cols{};
        for (std::size_t i = 0u; i < k; ++i) {
            full_rows[i] = sel_row[i];
            full_cols[i] = sel_col[i];
        }
        std::size_t rr = 0u;
        for (std::size_t r = 0u; r < N; ++r) {
            if ((used_rows & (1u << r)) == 0u) {
                full_rows[k + rr] = r;
                rem_rows[rr++] = r;
            }
        }
        std::size_t rc = 0u;
        for (std::size_t c = 0u; c < N; ++c) {
            if ((used_cols & (1u << c)) == 0u) {
                full_cols[k + rc] = c;
                rem_cols[rc++] = c;
            }
        }
        const int s_det = int512_sign(det_submatrix<N>(m, rem_rows, rem_cols, N - k));
        if (s_det != 0) {
            const int laplace = permutation_parity<N>(full_rows) * permutation_parity<N>(full_cols);
            return laplace * s_det;
        }
    }
    return 1;
}

struct IndexedPoint {
    Vec3Mm pos{};
    StableId id{};
    std::uint32_t orig_index{0u};
};

[[nodiscard]] bool indexed_point_less(const IndexedPoint& a, const IndexedPoint& b) noexcept {
    if (a.id != b.id) return a.id < b.id;
    return a.orig_index < b.orig_index;
}

template <std::size_t N> [[nodiscard]] int sort_with_parity(std::array<IndexedPoint, N>& pts) noexcept {
    int parity = 1;
    for (std::size_t i = 0u; i < N; ++i) {
        for (std::size_t j = 0u; j + 1u < N - i; ++j) {
            if (indexed_point_less(pts[j + 1u], pts[j])) {
                std::swap(pts[j], pts[j + 1u]);
                parity = -parity;
            }
        }
    }
    return parity;
}

} // namespace

int orient2d_mm(std::int64_t ax, std::int64_t ay, std::int64_t bx, std::int64_t by, std::int64_t cx,
                std::int64_t cy) noexcept {
    const Int256 bax = int256_sub(int256_from_i64(bx), int256_from_i64(ax));
    const Int256 bay = int256_sub(int256_from_i64(by), int256_from_i64(ay));
    const Int256 cax = int256_sub(int256_from_i64(cx), int256_from_i64(ax));
    const Int256 cay = int256_sub(int256_from_i64(cy), int256_from_i64(ay));
    const Int256 det = int256_sub(int256_mul(bax, cay), int256_mul(bay, cax));
    return int256_sign(det);
}

int orient3d_mm(Vec3Mm a, Vec3Mm b, Vec3Mm c, Vec3Mm d) noexcept {
    // Shewchuk-style error-bounded binary64 fast filter before exact Int256 fallback (1e-10 * perm bound provides
    // >1e5x IEEE-754 safety margin). Bounds checked before subtracting to avoid signed int64 overflow UB.
    if (in_binary64_filter_range(a) && in_binary64_filter_range(b) && in_binary64_filter_range(c) &&
        in_binary64_filter_range(d)) {
        const double bdx = static_cast<double>(b.x - a.x);
        const double bdy = static_cast<double>(b.y - a.y);
        const double bdz = static_cast<double>(b.z - a.z);
        const double cdx = static_cast<double>(c.x - a.x);
        const double cdy = static_cast<double>(c.y - a.y);
        const double cdz = static_cast<double>(c.z - a.z);
        const double ddx = static_cast<double>(d.x - a.x);
        const double ddy = static_cast<double>(d.y - a.y);
        const double ddz = static_cast<double>(d.z - a.z);
        const double p00 = cdy * ddz, p01 = cdz * ddy;
        const double p10 = cdx * ddz, p11 = cdz * ddx;
        const double p20 = cdx * ddy, p21 = cdy * ddx;
        const double det = bdx * (p00 - p01) - bdy * (p10 - p11) + bdz * (p20 - p21);
        const double perm = abs_binary64(bdx) * (abs_binary64(p00) + abs_binary64(p01)) +
                            abs_binary64(bdy) * (abs_binary64(p10) + abs_binary64(p11)) +
                            abs_binary64(bdz) * (abs_binary64(p20) + abs_binary64(p21));
        if (det > 1e-10 * perm) return 1;
        if (det < -1e-10 * perm) return -1;
    }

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

int insphere_mm(Vec3Mm a, Vec3Mm b, Vec3Mm c, Vec3Mm d, Vec3Mm e) noexcept {
    // Shewchuk-style error-bounded binary64 fast filter before exact Int512 fallback.
    if (in_binary64_filter_range(a) && in_binary64_filter_range(b) && in_binary64_filter_range(c) &&
        in_binary64_filter_range(d) && in_binary64_filter_range(e)) {
        const std::array<Vec3Mm, 4> pts_f{a, b, c, d};
        double mf[4][4]{};
        for (std::size_t i = 0u; i < 4u; ++i) {
            const double dx = static_cast<double>(pts_f[i].x - e.x);
            const double dy = static_cast<double>(pts_f[i].y - e.y);
            const double dz = static_cast<double>(pts_f[i].z - e.z);
            mf[i][0] = dx;
            mf[i][1] = dy;
            mf[i][2] = dz;
            mf[i][3] = dx * dx + dy * dy + dz * dz;
        }
        double det_sum = 0.0;
        double perm_sum = 0.0;
        for (std::size_t col = 0u; col < 4u; ++col) {
            double s[3][3]{};
            for (std::size_t r = 1u; r < 4u; ++r) {
                std::size_t sc = 0u;
                for (std::size_t cc = 0u; cc < 4u; ++cc) {
                    if (cc != col) s[r - 1u][sc++] = mf[r][cc];
                }
            }
            const double t0 = s[0][0] * (s[1][1] * s[2][2] - s[1][2] * s[2][1]);
            const double t1 = s[0][1] * (s[1][0] * s[2][2] - s[1][2] * s[2][0]);
            const double t2 = s[0][2] * (s[1][0] * s[2][1] - s[1][1] * s[2][0]);
            const double minor_det = t0 - t1 + t2;
            const double minor_perm =
                abs_binary64(s[0][0]) * (abs_binary64(s[1][1] * s[2][2]) + abs_binary64(s[1][2] * s[2][1])) +
                abs_binary64(s[0][1]) * (abs_binary64(s[1][0] * s[2][2]) + abs_binary64(s[1][2] * s[2][0])) +
                abs_binary64(s[0][2]) * (abs_binary64(s[1][0] * s[2][1]) + abs_binary64(s[1][1] * s[2][0]));
            const double term = mf[0][col] * minor_det;
            det_sum = ((col & 1u) == 0u) ? (det_sum + term) : (det_sum - term);
            perm_sum += abs_binary64(mf[0][col]) * minor_perm;
        }
        if (det_sum > 1e-10 * perm_sum) return -1;
        if (det_sum < -1e-10 * perm_sum) return 1;
    }

    const std::array<Vec3Mm, 4> pts{a, b, c, d};
    Int512 m[4][4]{};
    const Int512 ex = int512_from_i64(e.x);
    const Int512 ey = int512_from_i64(e.y);
    const Int512 ez = int512_from_i64(e.z);
    for (std::size_t i = 0u; i < 4u; ++i) {
        const Int512 dx = int512_sub(int512_from_i64(pts[i].x), ex);
        const Int512 dy = int512_sub(int512_from_i64(pts[i].y), ey);
        const Int512 dz = int512_sub(int512_from_i64(pts[i].z), ez);
        const Int512 r2 = int512_add(int512_add(int512_mul(dx, dx), int512_mul(dy, dy)), int512_mul(dz, dz));
        m[i][0] = dx;
        m[i][1] = dy;
        m[i][2] = dz;
        m[i][3] = r2;
    }
    return -int512_sign(det4x4(m));
}

int orient3d_sos_mm(Vec3Mm a, StableId ida, Vec3Mm b, StableId idb, Vec3Mm c, StableId idc, Vec3Mm d,
                    StableId idd) noexcept {
    const int exact = orient3d_mm(a, b, c, d);
    if (exact != 0) return exact;

    std::array<IndexedPoint, 4> pts{
        IndexedPoint{a, ida, 0u},
        IndexedPoint{b, idb, 1u},
        IndexedPoint{c, idc, 2u},
        IndexedPoint{d, idd, 3u},
    };
    const int parity = sort_with_parity<4u>(pts);

    // Shift by pts[0].pos to minimize bit magnitudes without affecting the 4x4 determinant
    const Int512 one = int512_from_i64(1LL);
    Int512 m[4][4]{};
    for (std::size_t i = 0u; i < 4u; ++i) {
        m[i][0] = one;
        m[i][1] = int512_sub(int512_from_i64(pts[i].pos.x), int512_from_i64(pts[0].pos.x));
        m[i][2] = int512_sub(int512_from_i64(pts[i].pos.y), int512_from_i64(pts[0].pos.y));
        m[i][3] = int512_sub(int512_from_i64(pts[i].pos.z), int512_from_i64(pts[0].pos.z));
    }
    return parity * sos_det_sorted<4u>(m);
}

int insphere_sos_mm(Vec3Mm a, StableId ida, Vec3Mm b, StableId idb, Vec3Mm c, StableId idc, Vec3Mm d, StableId idd,
                    Vec3Mm e, StableId ide) noexcept {
    const int exact = insphere_mm(a, b, c, d, e);
    if (exact != 0) return exact;

    std::array<IndexedPoint, 5> pts{
        IndexedPoint{a, ida, 0u}, IndexedPoint{b, idb, 1u}, IndexedPoint{c, idc, 2u},
        IndexedPoint{d, idd, 3u}, IndexedPoint{e, ide, 4u},
    };
    const int parity = sort_with_parity<5u>(pts);

    // Column order [1, w, x, y, z] where det == -det([1, x, y, z, w]) == insphere_mm
    const Int512 one = int512_from_i64(1LL);
    const Int512 x0 = int512_from_i64(pts[0].pos.x);
    const Int512 y0 = int512_from_i64(pts[0].pos.y);
    const Int512 z0 = int512_from_i64(pts[0].pos.z);
    Int512 m[5][5]{};
    for (std::size_t i = 0u; i < 5u; ++i) {
        const Int512 dx = int512_sub(int512_from_i64(pts[i].pos.x), x0);
        const Int512 dy = int512_sub(int512_from_i64(pts[i].pos.y), y0);
        const Int512 dz = int512_sub(int512_from_i64(pts[i].pos.z), z0);
        const Int512 r2 = int512_add(int512_add(int512_mul(dx, dx), int512_mul(dy, dy)), int512_mul(dz, dz));
        m[i][0] = one;
        m[i][1] = r2;
        m[i][2] = dx;
        m[i][3] = dy;
        m[i][4] = dz;
    }
    return parity * sos_det_sorted<5u>(m);
}

std::vector<DelaunayTet3D> delaunay_tetrahedralize_3d(std::span<const DelaunayVertex3D> vertices) {
    if (vertices.size() < 4u) return {};

    // Canonicalize insertion order strictly by ascending StableId for permutation-invariant topology (§3.6)
    std::vector<std::uint32_t> order(vertices.size());
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [&](std::uint32_t ia, std::uint32_t ib) {
        if (vertices[ia].id != vertices[ib].id) return vertices[ia].id < vertices[ib].id;
        return ia < ib;
    });

    Vec3Mm pmin = vertices[0].pos;
    Vec3Mm pmax = vertices[0].pos;
    for (const auto& v : vertices) {
        pmin.x = std::min(pmin.x, v.pos.x);
        pmin.y = std::min(pmin.y, v.pos.y);
        pmin.z = std::min(pmin.z, v.pos.z);
        pmax.x = std::max(pmax.x, v.pos.x);
        pmax.y = std::max(pmax.y, v.pos.y);
        pmax.z = std::max(pmax.z, v.pos.z);
    }
    const std::int64_t span_x = std::max<std::int64_t>(1000LL, pmax.x - pmin.x);
    const std::int64_t span_y = std::max<std::int64_t>(1000LL, pmax.y - pmin.y);
    const std::int64_t span_z = std::max<std::int64_t>(1000LL, pmax.z - pmin.z);
    const std::int64_t span = std::max({span_x, span_y, span_z});
    const Vec3Mm mid{pmin.x + span_x / 2LL, pmin.y + span_y / 2LL, pmin.z + span_z / 2LL};
    const std::int64_t big = (span <= (1LL << 45)) ? (span * 64LL) : (1LL << 50);

    const std::uint32_t n = static_cast<std::uint32_t>(vertices.size());
    std::vector<DelaunayVertex3D> pts(vertices.begin(), vertices.end());
    pts.push_back(DelaunayVertex3D{Vec3Mm{mid.x - big, mid.y - big, mid.z - big}, StableId{UINT64_MAX, 0ull}});
    pts.push_back(DelaunayVertex3D{Vec3Mm{mid.x + 5LL * big, mid.y - big, mid.z - big}, StableId{UINT64_MAX, 1ull}});
    pts.push_back(DelaunayVertex3D{Vec3Mm{mid.x - big, mid.y + 5LL * big, mid.z - big}, StableId{UINT64_MAX, 2ull}});
    pts.push_back(DelaunayVertex3D{Vec3Mm{mid.x - big, mid.y - big, mid.z + 5LL * big}, StableId{UINT64_MAX, 3ull}});

    auto orient_positive = [&](std::array<std::uint32_t, 4>& tet) {
        if (orient3d_sos_mm(pts[tet[0]].pos, pts[tet[0]].id, pts[tet[1]].pos, pts[tet[1]].id, pts[tet[2]].pos,
                            pts[tet[2]].id, pts[tet[3]].pos, pts[tet[3]].id) < 0) {
            std::swap(tet[2], tet[3]);
        }
    };

    struct TriFace {
        std::uint32_t a{0u};
        std::uint32_t b{0u};
        std::uint32_t c{0u};
        std::array<std::uint32_t, 3> sorted_key{};
    };

    std::vector<std::array<std::uint32_t, 4>> tets;
    {
        std::array<std::uint32_t, 4> super_tet{n, n + 1u, n + 2u, n + 3u};
        orient_positive(super_tet);
        tets.push_back(super_tet);
    }

    for (std::uint32_t vi : order) {
        const auto& vp = pts[vi];
        std::vector<TriFace> cavity_faces;
        std::vector<std::array<std::uint32_t, 4>> next_tets;
        next_tets.reserve(tets.size());

        for (const auto& t : tets) {
            const int in_sph = insphere_sos_mm(pts[t[0]].pos, pts[t[0]].id, pts[t[1]].pos, pts[t[1]].id, pts[t[2]].pos,
                                               pts[t[2]].id, pts[t[3]].pos, pts[t[3]].id, vp.pos, vp.id);
            if (in_sph > 0) {
                const std::uint32_t faces[4][3] = {
                    {t[1], t[2], t[3]},
                    {t[0], t[3], t[2]},
                    {t[0], t[1], t[3]},
                    {t[0], t[2], t[1]},
                };
                for (int fi = 0; fi < 4; ++fi) {
                    std::array<std::uint32_t, 3> key{faces[fi][0], faces[fi][1], faces[fi][2]};
                    std::sort(key.begin(), key.end());
                    cavity_faces.push_back(TriFace{faces[fi][0], faces[fi][1], faces[fi][2], key});
                }
            } else {
                next_tets.push_back(t);
            }
        }

        std::sort(cavity_faces.begin(), cavity_faces.end(),
                  [](const TriFace& lhs, const TriFace& rhs) { return lhs.sorted_key < rhs.sorted_key; });
        for (std::size_t i = 0u; i < cavity_faces.size();) {
            std::size_t j = i + 1u;
            while (j < cavity_faces.size() && cavity_faces[j].sorted_key == cavity_faces[i].sorted_key) {
                ++j;
            }
            if (j - i == 1u) {
                std::array<std::uint32_t, 4> nt{cavity_faces[i].a, cavity_faces[i].b, cavity_faces[i].c, vi};
                orient_positive(nt);
                next_tets.push_back(nt);
            }
            i = j;
        }
        tets = std::move(next_tets);
    }

    auto id_less = [&](std::uint32_t ia, std::uint32_t ib) {
        if (vertices[ia].id != vertices[ib].id) return vertices[ia].id < vertices[ib].id;
        return ia < ib;
    };

    std::vector<DelaunayTet3D> out;
    for (auto t : tets) {
        if (t[0] >= n || t[1] >= n || t[2] >= n || t[3] >= n) continue;
        if (orient3d_mm(pts[t[0]].pos, pts[t[1]].pos, pts[t[2]].pos, pts[t[3]].pos) == 0) continue;
        // Canonicalize positively-oriented tet by putting smallest StableId at v[0]
        // and ordering (v[1], v[2], v[3]) canonically among the 3 rotations (preserving orientation sign).
        std::size_t min_pos = 0u;
        for (std::size_t i = 1u; i < 4u; ++i) {
            if (id_less(t[i], t[min_pos])) min_pos = i;
        }
        if (min_pos == 1u) {
            t = {t[1], t[0], t[3], t[2]};
        } else if (min_pos == 2u) {
            t = {t[2], t[3], t[0], t[1]};
        } else if (min_pos == 3u) {
            t = {t[3], t[2], t[1], t[0]};
        }
        if (id_less(t[2], t[1]) && id_less(t[2], t[3])) {
            t = {t[0], t[2], t[3], t[1]};
        } else if (id_less(t[3], t[1]) && id_less(t[3], t[2])) {
            t = {t[0], t[3], t[1], t[2]};
        }
        out.push_back(DelaunayTet3D{t});
    }

    std::sort(out.begin(), out.end(), [&](const DelaunayTet3D& lhs, const DelaunayTet3D& rhs) {
        for (std::size_t k = 0u; k < 4u; ++k) {
            if (id_less(lhs.v[k], rhs.v[k])) return true;
            if (id_less(rhs.v[k], lhs.v[k])) return false;
        }
        return false;
    });
    return out;
}

} // namespace islwe::math
