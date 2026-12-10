#include "islwe/math/predicates.hpp"

namespace islwe::math {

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
