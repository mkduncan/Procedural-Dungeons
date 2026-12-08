// Standalone reproducer for MSVC 19.51.36263 x64 /O2 signed-remainder miscompilation in the
// pre-8a9ec7d islwe::floor_div implementation on exact negative multiples of powers of two.
//
// Build & run with MSVC 19.51.36263 (x64):
//   cl /nologo /Od /EHsc /Fe:repro_od.exe tests/repro/msvc_1951_floor_div_o2.cpp && repro_od.exe
//   cl /nologo /O2 /fp:strict /EHsc /FA /Fe:repro_o2.exe tests/repro/msvc_1951_floor_div_o2.cpp && repro_o2.exe
//
// Expected under /Od:  loop_mismatches=0 (exit 0)
// Observed under /O2:  loop_mismatches=4 (exit 1) on i = -1024, -768, -512, -256 because MSVC lowers
//   `r = a % 256` for negative `a` as `movzx ecx, al; sub rcx, 256` without testing `al == 0`,
//   producing r = -256 instead of 0 and decrementing q by 1.
// The unsigned-magnitude rewrite in islwe_core/include/islwe/core/checked_math.hpp avoids this
// signed-remainder codegen path and reports 0 mismatches under both /Od and /O2.

#include <cstdint>
#include <cstdio>

static inline constexpr std::int64_t floor_div_signed_old(std::int64_t a, std::int64_t m) noexcept {
    const std::int64_t q = a / m;
    const std::int64_t r = a % m;
    return (r < 0) ? (q - 1) : q;
}

static inline constexpr std::int64_t floor_div_unsigned_new(std::int64_t a, std::int64_t m) noexcept {
    if (a >= 0) return a / m;
    const std::uint64_t um = static_cast<std::uint64_t>(m);
    const std::uint64_t mag = 0ull - static_cast<std::uint64_t>(a);
    const std::uint64_t q_mag = (mag + (um - 1ull)) / um;
    return static_cast<std::int64_t>(0ull - q_mag);
}

int main() {
    std::int64_t old_mismatches = 0;
    std::int64_t new_mismatches = 0;
    for (std::int64_t i = -1024; i <= 1024; ++i) {
        volatile std::int64_t vi = i;
        const std::int64_t got_old = floor_div_signed_old(vi, 256);
        const std::int64_t got_new = floor_div_unsigned_new(vi, 256);
        const std::int64_t exp = (vi >= 0) ? (vi / 256) : -(((-vi) + 255) / 256);
        if (got_old != exp) {
            std::printf("OLD_MISMATCH i=%lld got=%lld exp=%lld\n", (long long)i, (long long)got_old, (long long)exp);
            ++old_mismatches;
        }
        if (got_new != exp) {
            std::printf("NEW_MISMATCH i=%lld got=%lld exp=%lld\n", (long long)i, (long long)got_new, (long long)exp);
            ++new_mismatches;
        }
    }
    std::printf("old_mismatches=%lld new_mismatches=%lld\n", (long long)old_mismatches, (long long)new_mismatches);
    return (old_mismatches != 0 || new_mismatches != 0) ? 1 : 0;
}
