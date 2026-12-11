// Host C++23 deterministic lookup-table generator (§2.3, §15.2.2)
// Produces bit-identical headers across MSVC x64, GCC x64, Clang x64, and GCC ARM64
// without calling host <cmath> transcendentals.

#include "islwe/core/crypto.hpp"
#include "islwe/core/types.hpp"

#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kTwoPi = 2.0 * kPi;
inline constexpr double kHalfPi = 0.5 * kPi;

constexpr double det_abs(double x) noexcept {
    return (x < 0.0) ? -x : x;
}

constexpr double det_wrap_pi(double x) noexcept {
    // Reduce x into [-kPi, kPi] deterministically
    const double q =
        static_cast<double>(static_cast<std::int64_t>((x >= 0.0) ? (x / kTwoPi + 0.5) : (x / kTwoPi - 0.5)));
    double r = x - q * kTwoPi;
    while (r > kPi)
        r -= kTwoPi;
    while (r < -kPi)
        r += kTwoPi;
    return r;
}

constexpr double det_sin(double x) noexcept {
    double a = det_wrap_pi(x);
    if (a > kHalfPi) a = kPi - a;
    if (a < -kHalfPi) a = -kPi - a;
    const double a2 = a * a;
    double term = a;
    double sum = a;
    for (int k = 1; k <= 12; ++k) {
        term *= -a2 / static_cast<double>((2 * k) * (2 * k + 1));
        sum += term;
    }
    return sum;
}

constexpr double det_cos(double x) noexcept {
    return det_sin(x + kHalfPi);
}

constexpr double det_sqrt(double x) noexcept {
    if (x <= 0.0) return 0.0;
    double y = (x >= 1.0) ? x : 1.0;
    // Scale binary exponent cleanly for fast, identical convergence
    std::int64_t shift = 0;
    double scaled = x;
    while (scaled >= 4.0) {
        scaled *= 0.25;
        ++shift;
    }
    while (scaled < 1.0) {
        scaled *= 4.0;
        --shift;
    }
    y = 0.5 * (1.0 + scaled);
    for (int i = 0; i < 8; ++i) {
        y = 0.5 * (y + scaled / y);
    }
    while (shift > 0) {
        y *= 2.0;
        --shift;
    }
    while (shift < 0) {
        y *= 0.5;
        ++shift;
    }
    return y;
}

constexpr double det_atan(double z) noexcept {
    bool neg = false;
    if (z < 0.0) {
        neg = true;
        z = -z;
    }
    bool inv = false;
    if (z > 1.0) {
        inv = true;
        z = 1.0 / z;
    }
    // Argument reduction atan(z) = pi/6 + atan((z*sqrt(3)-1)/(sqrt(3)+z))
    constexpr double kSqrt3 = 1.73205080756887729352;
    constexpr double kPiOver6 = kPi / 6.0;
    bool reduced = false;
    if (z > 0.2679491924311227) {
        reduced = true;
        z = (z * kSqrt3 - 1.0) / (kSqrt3 + z);
    }
    const double z2 = z * z;
    double term = z;
    double sum = z;
    for (int k = 1; k <= 14; ++k) {
        term *= -z2;
        sum += term / static_cast<double>(2 * k + 1);
    }
    double r = reduced ? (kPiOver6 + sum) : sum;
    if (inv) r = kHalfPi - r;
    return neg ? -r : r;
}

constexpr double det_acos(double x) noexcept {
    if (x >= 1.0) return 0.0;
    if (x <= -1.0) return kPi;
    if (x == 0.0) return kHalfPi;
    const double s = det_sqrt(1.0 - x * x);
    const double a = det_atan(s / det_abs(x));
    return (x > 0.0) ? a : (kPi - a);
}

constexpr double det_log(double x) noexcept {
    if (x <= 0.0) return -1e30;
    constexpr double kLn2 = 0.69314718055994530942;
    int k = 0;
    while (x >= 1.4142135623730951) {
        x *= 0.5;
        ++k;
    }
    while (x < 0.7071067811865476) {
        x *= 2.0;
        --k;
    }
    const double y = (x - 1.0) / (x + 1.0);
    const double y2 = y * y;
    double p = y;
    double sum = 0.0;
    for (int n = 1; n <= 23; n += 2) {
        sum += p / static_cast<double>(n);
        p *= y2;
    }
    return 2.0 * sum + static_cast<double>(k) * kLn2;
}

constexpr double det_exp(double x) noexcept {
    if (x > 700.0) return 1e300;
    if (x < -700.0) return 0.0;
    constexpr double kLn2 = 0.69314718055994530942;
    const int k = static_cast<int>((x >= 0.0) ? (x / kLn2 + 0.5) : (x / kLn2 - 0.5));
    const double r = x - static_cast<double>(k) * kLn2;
    double term = 1.0;
    double sum = 1.0;
    for (int n = 1; n <= 24; ++n) {
        term *= r / static_cast<double>(n);
        sum += term;
    }
    int kk = k;
    while (kk > 0) {
        sum *= 2.0;
        --kk;
    }
    while (kk < 0) {
        sum *= 0.5;
        ++kk;
    }
    return sum;
}

constexpr double det_pow10(double db) noexcept {
    constexpr double kLn10Over20 = 2.30258509299404568402 / 20.0;
    return det_exp(db * kLn10Over20);
}

std::string fmt_float(float v) {
    if (v == 0.0f) return "0.0f";
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "%.9g", static_cast<double>(v));
    std::string s(buf);
    if (s.find('.') == std::string::npos && s.find('e') == std::string::npos && s.find('E') == std::string::npos) {
        s += ".0";
    }
    s += 'f';
    return s;
}

void write_file_checked(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        std::cerr << "ERROR: cannot write generated table header: " << path << "\n";
        std::exit(1);
    }
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    ofs.close();
}

// =============================================================================
// 1. MC/DC Edge-Component Lookup Tables (mc_dc_tables.hpp)
// =============================================================================
void emit_mc_dc_tables(const std::filesystem::path& out_dir) {
    constexpr int kCubeEdges[12][2] = {
        {0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7},
    };
    struct CubeFaceDesc {
        int c[4];
        int e[4];
    };
    constexpr CubeFaceDesc kCubeFaces[6] = {
        {{0, 1, 3, 2}, {0, 5, 1, 4}},   {{4, 5, 7, 6}, {2, 7, 3, 6}},  {{0, 1, 5, 4}, {0, 9, 2, 8}},
        {{2, 3, 7, 6}, {1, 11, 3, 10}}, {{0, 2, 6, 4}, {4, 10, 6, 8}}, {{1, 3, 7, 5}, {5, 11, 7, 9}},
    };

    std::array<std::uint16_t, 256> edge_bits{};
    std::array<std::uint8_t, 256> ambig_faces{};
    std::array<std::uint8_t, 256> may_split{};
    std::array<std::uint8_t, 256> comp_count{};
    std::array<std::array<std::uint8_t, 12>, 256> edge_comp{};
    std::vector<std::uint8_t> hash_bytes;

    for (std::size_t m = 0u; m < 256u; ++m) {
        edge_comp[m].fill(255u);
        std::uint16_t eb = 0u;
        for (std::size_t e = 0u; e < 12u; ++e) {
            const bool a = ((m >> kCubeEdges[e][0]) & 1u) != 0u;
            const bool b = ((m >> kCubeEdges[e][1]) & 1u) != 0u;
            if (a != b) eb = static_cast<std::uint16_t>(eb | static_cast<std::uint16_t>(1u << e));
        }
        edge_bits[m] = eb;

        std::uint8_t uf[12]{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
        auto find_r = [&](std::uint8_t a) noexcept -> std::uint8_t {
            while (uf[a] != a)
                a = uf[a];
            return a;
        };
        auto unite = [&](std::uint8_t a, std::uint8_t b) noexcept {
            const std::uint8_t ra = find_r(a);
            const std::uint8_t rb = find_r(b);
            if (ra != rb) uf[rb] = ra;
        };

        std::uint8_t af = 0u;
        for (int f = 0; f < 6; ++f) {
            const bool n0 = ((m >> kCubeFaces[f].c[0]) & 1u) != 0u;
            const bool n1 = ((m >> kCubeFaces[f].c[1]) & 1u) != 0u;
            const bool n2 = ((m >> kCubeFaces[f].c[2]) & 1u) != 0u;
            const bool n3 = ((m >> kCubeFaces[f].c[3]) & 1u) != 0u;
            const bool b0 = (n0 != n1), b1 = (n1 != n2), b2 = (n2 != n3), b3 = (n3 != n0);
            const int cnt = (b0 ? 1 : 0) + (b1 ? 1 : 0) + (b2 ? 1 : 0) + (b3 ? 1 : 0);
            if (cnt == 4) {
                af = static_cast<std::uint8_t>(af | static_cast<std::uint8_t>(1u << f));
            } else if (cnt == 2) {
                int pair[2]{};
                int pi = 0;
                if (b0) pair[pi++] = kCubeFaces[f].e[0];
                if (b1) pair[pi++] = kCubeFaces[f].e[1];
                if (b2) pair[pi++] = kCubeFaces[f].e[2];
                if (b3) pair[pi++] = kCubeFaces[f].e[3];
                unite(static_cast<std::uint8_t>(pair[0]), static_cast<std::uint8_t>(pair[1]));
            }
        }
        ambig_faces[m] = af;

        std::array<std::uint8_t, 12> root_to_id{};
        root_to_id.fill(255u);
        std::uint8_t next_id = 0u;
        for (std::size_t e = 0u; e < 12u; ++e) {
            if (((eb >> e) & 1u) == 0u) continue;
            const std::uint8_t r = find_r(static_cast<std::uint8_t>(e));
            if (root_to_id[r] == 255u) root_to_id[r] = next_id++;
            edge_comp[m][e] = root_to_id[r];
        }
        comp_count[m] = next_id;
        may_split[m] = (af != 0u || next_id > 1u) ? 1u : 0u;

        islwe::append_u16_le(hash_bytes, edge_bits[m]);
        hash_bytes.push_back(ambig_faces[m]);
        hash_bytes.push_back(may_split[m]);
        hash_bytes.push_back(comp_count[m]);
        for (std::size_t e = 0u; e < 12u; ++e)
            hash_bytes.push_back(edge_comp[m][e]);
    }
    const auto digest = islwe::blake3_hash(hash_bytes);

    std::string s = "// Auto-generated by islwe_tablegen (§2.3) - DO NOT EDIT\n#pragma once\n\n#include "
                    "<array>\n#include <cstdint>\n\nnamespace islwe::tables {\n\n";
    s += "inline constexpr std::array<std::uint16_t, 256> kDcMaskEdgeBits = {\n";
    for (std::size_t i = 0u; i < 256u; i += 16u) {
        s += "    ";
        for (std::size_t j = 0u; j < 16u; ++j) {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "0x%03Xu", static_cast<unsigned int>(edge_bits[i + j]));
            s += buf;
            if (i + j < 255u) s += (j == 15u) ? "," : ", ";
        }
        s += '\n';
    }
    s += "};\n\ninline constexpr std::array<std::uint8_t, 256> kDcMaskAmbiguousFaces = {\n";
    for (std::size_t i = 0u; i < 256u; i += 16u) {
        s += "    ";
        for (std::size_t j = 0u; j < 16u; ++j) {
            s += std::to_string(ambig_faces[i + j]) + "u";
            if (i + j < 255u) s += (j == 15u) ? "," : ", ";
        }
        s += '\n';
    }
    s += "};\n\ninline constexpr std::array<std::uint8_t, 256> kDcMaskMaySplit = {\n";
    for (std::size_t i = 0u; i < 256u; i += 16u) {
        s += "    ";
        for (std::size_t j = 0u; j < 16u; ++j) {
            s += std::to_string(may_split[i + j]) + "u";
            if (i + j < 255u) s += (j == 15u) ? "," : ", ";
        }
        s += '\n';
    }
    s += "};\n\ninline constexpr std::array<std::uint8_t, 256> kDcMaskComponentCount = {\n";
    for (std::size_t i = 0u; i < 256u; i += 16u) {
        s += "    ";
        for (std::size_t j = 0u; j < 16u; ++j) {
            s += std::to_string(comp_count[i + j]) + "u";
            if (i + j < 255u) s += (j == 15u) ? "," : ", ";
        }
        s += '\n';
    }
    s += "};\n\ninline constexpr std::array<std::array<std::uint8_t, 12>, 256> kDcMaskEdgeComponent = {{\n";
    for (std::size_t m = 0u; m < 256u; ++m) {
        s += "    {{";
        for (std::size_t e = 0u; e < 12u; ++e) {
            s += std::to_string(edge_comp[m][e]) + "u";
            if (e < 11u) s += ", ";
        }
        s += (m < 255u) ? "}},\n" : "}}\n";
    }
    s += "}};\n\ninline constexpr std::array<std::uint8_t, 32> kMcDcTableBlake3 = {\n    ";
    for (std::size_t i = 0; i < 32; ++i) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "0x%02Xu", static_cast<unsigned int>(digest[i]));
        s += buf;
        if (i < 31) s += (i == 15) ? ",\n    " : ", ";
    }
    s += "\n};\n\n} // namespace islwe::tables\n";
    write_file_checked(out_dir / "islwe" / "tables" / "mc_dc_tables.hpp", s);
}

// =============================================================================
// 2. 64-Sample Owen-Scrambled Sobol + 16x16 Blue Noise (blue_noise_64.hpp)
// =============================================================================
constexpr std::uint32_t owen_scramble(std::uint32_t x, std::uint32_t seed) noexcept {
    // Reversible Owen dyadic tree permutation via deterministic Laine-Karras hash on reversed bits
    std::uint32_t v = 0u;
    for (int i = 0; i < 32; ++i) {
        if ((x >> i) & 1u) v |= (1u << (31 - i));
    }
    v += seed;
    v ^= v * 0x6c50b47cu;
    v ^= v * 0xb82f1e52u;
    v ^= v * 0xc7afe638u;
    v ^= v * 0x8d22f6e6u;
    std::uint32_t out = 0u;
    for (int i = 0; i < 32; ++i) {
        if ((v >> i) & 1u) out |= (1u << (31 - i));
    }
    return out;
}

void emit_blue_noise_64(const std::filesystem::path& out_dir) {
    std::array<std::array<std::uint16_t, 2>, 64> sobol_u16{};
    std::array<std::array<float, 2>, 64> sobol_f{};
    std::vector<std::uint8_t> hash_bytes;

    // 2D Sobol direction vectors (dim 0: van der Corput, dim 1: x + 1 polynomial)
    std::array<std::uint32_t, 32> v1{};
    for (std::size_t k = 0u; k < 32u; ++k)
        v1[k] = 1u << (31u - k);
    for (std::size_t k = 1u; k < 32u; ++k)
        v1[k] ^= (v1[k - 1u] >> 1u);

    for (std::size_t i = 0u; i < 64u; ++i) {
        const std::uint32_t g = static_cast<std::uint32_t>(i) ^ (static_cast<std::uint32_t>(i) >> 1u);
        std::uint32_t raw0 = 0u;
        std::uint32_t raw1 = 0u;
        for (std::size_t b = 0u; b < 32u; ++b) {
            if ((g >> b) & 1u) {
                raw0 ^= (1u << (31u - b));
                raw1 ^= v1[b];
            }
        }
        const std::uint32_t s0 = owen_scramble(raw0, 0x9E3779B9u);
        const std::uint32_t s1 = owen_scramble(raw1, 0xBB67AE85u);
        sobol_u16[i][0] = static_cast<std::uint16_t>(s0 >> 16);
        sobol_u16[i][1] = static_cast<std::uint16_t>(s1 >> 16);
        sobol_f[i][0] = static_cast<float>(static_cast<double>(s0) * (1.0 / 4294967296.0));
        sobol_f[i][1] = static_cast<float>(static_cast<double>(s1) * (1.0 / 4294967296.0));
        islwe::append_u16_le(hash_bytes, sobol_u16[i][0]);
        islwe::append_u16_le(hash_bytes, sobol_u16[i][1]);
    }

    // Deterministic 16x16 rank-permuted blue-noise tile (0..255 permutation via farthest-point toroidal integer scan)
    std::array<std::uint8_t, 256> tile{};
    std::array<bool, 256> used{};
    tile[0] = 0u;
    used[0] = true;
    int placed_x[256]{};
    int placed_y[256]{};
    int placed_n = 1;
    placed_x[0] = 0;
    placed_y[0] = 0;
    for (int rank = 1; rank < 256; ++rank) {
        int best_idx = -1;
        int best_min_d2 = -1;
        int best_sum_d2 = -1;
        for (int y = 0; y < 16; ++y) {
            for (int x = 0; x < 16; ++x) {
                const std::size_t idx = static_cast<std::size_t>(y) * 16u + static_cast<std::size_t>(x);
                if (used[idx]) continue;
                int min_d2 = 1000000;
                int sum_d2 = 0;
                for (int p = 0; p < placed_n; ++p) {
                    int dx = x - placed_x[p];
                    if (dx < 0) dx = -dx;
                    if (dx > 8) dx = 16 - dx;
                    int dy = y - placed_y[p];
                    if (dy < 0) dy = -dy;
                    if (dy > 8) dy = 16 - dy;
                    const int d2 = dx * dx + dy * dy;
                    if (d2 < min_d2) min_d2 = d2;
                    sum_d2 += d2;
                }
                if (min_d2 > best_min_d2 || (min_d2 == best_min_d2 && sum_d2 > best_sum_d2)) {
                    best_min_d2 = min_d2;
                    best_sum_d2 = sum_d2;
                    best_idx = static_cast<int>(idx);
                }
            }
        }
        const std::size_t ubest = static_cast<std::size_t>(best_idx);
        used[ubest] = true;
        tile[ubest] = static_cast<std::uint8_t>(rank);
        placed_x[placed_n] = best_idx % 16;
        placed_y[placed_n] = best_idx / 16;
        ++placed_n;
    }
    hash_bytes.insert(hash_bytes.end(), tile.begin(), tile.end());
    const auto digest = islwe::blake3_hash(hash_bytes);

    std::string s = "// Auto-generated by islwe_tablegen (§2.3) - DO NOT EDIT\n#pragma once\n\n#include "
                    "<array>\n#include <cstdint>\n\nnamespace islwe::tables {\n\n";
    s += "inline constexpr std::array<std::array<std::uint16_t, 2>, 64> kOwenSobolBlueNoise64 = {{\n";
    for (std::size_t i = 0u; i < 64u; ++i) {
        s += "    {{" + std::to_string(sobol_u16[i][0]) + "u, " + std::to_string(sobol_u16[i][1]) + "u}}";
        s += (i < 63u) ? ",\n" : "\n";
    }
    s += "}};\n\ninline constexpr std::array<std::array<float, 2>, 64> kOwenSobolBlueNoise64F = {{\n";
    for (std::size_t i = 0u; i < 64u; ++i) {
        s += "    {{" + fmt_float(sobol_f[i][0]) + ", " + fmt_float(sobol_f[i][1]) + "}}";
        s += (i < 63u) ? ",\n" : "\n";
    }
    s += "}};\n\ninline constexpr std::array<std::uint8_t, 256> kBlueNoiseTile16x16 = {\n";
    for (std::size_t i = 0u; i < 256u; i += 16u) {
        s += "    ";
        for (std::size_t j = 0u; j < 16u; ++j) {
            s += std::to_string(tile[i + j]) + "u";
            if (i + j < 255u) s += (j == 15u) ? "," : ", ";
        }
        s += '\n';
    }
    s += "};\n\ninline constexpr std::array<std::uint8_t, 32> kBlueNoiseTableBlake3 = {\n    ";
    for (std::size_t i = 0; i < 32; ++i) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "0x%02Xu", static_cast<unsigned int>(digest[i]));
        s += buf;
        if (i < 31) s += (i == 15) ? ",\n    " : ", ";
    }
    s += "\n};\n\n} // namespace islwe::tables\n";
    write_file_checked(out_dir / "islwe" / "tables" / "blue_noise_64.hpp", s);
}

// =============================================================================
// 3. §15.2.2 72-Direction Spherical-Head-and-Pinna HRTF (hrtf_table_72.hpp)
// =============================================================================
void fft_512(double* re, double* im, bool inverse) noexcept {
    constexpr int N = 512;
    for (int i = 1, j = 0; i < N; ++i) {
        int bit = N >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) {
            const double tr = re[i];
            re[i] = re[j];
            re[j] = tr;
            const double ti = im[i];
            im[i] = im[j];
            im[j] = ti;
        }
    }
    for (int len = 2; len <= N; len <<= 1) {
        const double ang = (inverse ? 1.0 : -1.0) * kTwoPi / static_cast<double>(len);
        const double wlen_re = det_cos(ang);
        const double wlen_im = det_sin(ang);
        for (int i = 0; i < N; i += len) {
            double w_re = 1.0;
            double w_im = 0.0;
            for (int j = 0; j < len / 2; ++j) {
                const int u = i + j;
                const int v = u + len / 2;
                const double vr = re[v] * w_re - im[v] * w_im;
                const double vi = re[v] * w_im + im[v] * w_re;
                re[v] = re[u] - vr;
                im[v] = im[u] - vi;
                re[u] += vr;
                im[u] += vi;
                const double next_re = w_re * wlen_re - w_im * wlen_im;
                w_im = w_re * wlen_im + w_im * wlen_re;
                w_re = next_re;
            }
        }
    }
    if (inverse) {
        constexpr double inv_n = 1.0 / static_cast<double>(N);
        for (int i = 0; i < N; ++i) {
            re[i] *= inv_n;
            im[i] *= inv_n;
        }
    }
}

double biquad_peak_mag(double f_hz, double fc_hz, double q, double gain_db) noexcept {
    constexpr double fs = 48000.0;
    const double A = det_pow10(gain_db * 0.5); // 10^(gain_db/40)
    const double w0 = kTwoPi * fc_hz / fs;
    const double sinw = det_sin(w0);
    const double cosw = det_cos(w0);
    const double alpha = sinw / (2.0 * q);
    const double b0 = 1.0 + alpha * A;
    const double b1 = -2.0 * cosw;
    const double b2 = 1.0 - alpha * A;
    const double a0 = 1.0 + alpha / A;
    const double a1 = -2.0 * cosw;
    const double a2 = 1.0 - alpha / A;
    const double w = kTwoPi * f_hz / fs;
    const double cw = det_cos(w), sw = det_sin(w);
    const double c2w = det_cos(2.0 * w), s2w = det_sin(2.0 * w);
    const double num_re = b0 + b1 * cw + b2 * c2w;
    const double num_im = -b1 * sw - b2 * s2w;
    const double den_re = a0 + a1 * cw + a2 * c2w;
    const double den_im = -a1 * sw - a2 * s2w;
    const double num2 = num_re * num_re + num_im * num_im;
    const double den2 = den_re * den_re + den_im * den_im;
    return det_sqrt(num2 / (den2 > 1e-24 ? den2 : 1e-24));
}

void compute_ear_fir_256(double el_deg, double az_deg, int ear_sign, float out_fir[256], float& out_itd) {
    constexpr double fs = 48000.0;
    constexpr double a_m = 0.0875;
    constexpr double c_mps = 343.0;
    constexpr double omega0 = 2.0 * c_mps / a_m;

    const double el = el_deg * (kPi / 180.0);
    const double az = az_deg * (kPi / 180.0);
    const double dx = det_cos(el) * det_sin(az);
    const double cos_theta =
        (dx * static_cast<double>(ear_sign) > 1.0)
            ? 1.0
            : ((dx * static_cast<double>(ear_sign) < -1.0) ? -1.0 : dx * static_cast<double>(ear_sign));
    const double theta_ear = det_acos(cos_theta);
    const double tau = (theta_ear <= kHalfPi) ? ((a_m / c_mps) * (1.0 - det_cos(theta_ear)))
                                              : ((a_m / c_mps) * (1.0 + theta_ear - kHalfPi));
    out_itd = static_cast<float>(fs * tau);

    const double alpha = 1.05 + 0.95 * cos_theta;
    const double u_front = 0.5 * (1.0 + det_cos(az));
    const double f_pinna = 1650.0 + 18350.0 * u_front * u_front;
    const double f_notch = 6500.0 + 2800.0 * det_sin(el);
    const double notch_db = -7.0 + (-5.0) * u_front; // -12 dB front, -7 dB rear

    double re[512]{};
    double im[512]{};
    for (int k = 0; k <= 256; ++k) {
        const double f_hz = static_cast<double>(k) * (fs / 512.0);
        const double omega = kTwoPi * f_hz;
        const double w_ratio = omega / omega0;
        const double w2 = w_ratio * w_ratio;
        const double h_head = det_sqrt((1.0 + alpha * alpha * w2) / (1.0 + w2));
        const double h_p1 = biquad_peak_mag(f_hz, 4100.0, 3.0, 4.0);
        const double h_n1 = biquad_peak_mag(f_hz, f_notch, 4.5, notch_db);
        const double r_p = f_hz / f_pinna;
        const double h_rear = 1.0 / det_sqrt(1.0 + r_p * r_p);
        double mag = h_head * h_p1 * h_n1 * h_rear;
        if (mag < 1e-4) mag = 1e-4;
        re[k] = det_log(mag);
        if (k > 0 && k < 256) re[512 - k] = re[k];
    }

    // Real-cepstrum Hilbert minimum-phase conversion (§15.2.2)
    fft_512(re, im, true); // c[n]
    double cep_re[512]{};
    double cep_im[512]{};
    cep_re[0] = re[0];
    for (int n = 1; n < 256; ++n)
        cep_re[n] = 2.0 * re[n];
    cep_re[256] = re[256];
    fft_512(cep_re, cep_im, false); // ln H(w) = ln|H| + j*phi

    for (int k = 0; k < 512; ++k) {
        const double amp = det_exp(cep_re[k]);
        cep_re[k] = amp * det_cos(cep_im[k]);
        cep_im[k] = amp * det_sin(cep_im[k]);
    }
    fft_512(cep_re, cep_im, true); // h_min[n]

    // Causal half-Hann taper over taps 224..255 truncating cleanly to 256 taps
    for (int n = 0; n < 256; ++n) {
        double win = 1.0;
        if (n >= 224) {
            const double t = static_cast<double>(n - 224) / 31.0;
            win = 0.5 * (1.0 + det_cos(kPi * t));
        }
        out_fir[n] = static_cast<float>(cep_re[n] * win);
    }
}

void emit_hrtf_table_72(const std::filesystem::path& out_dir) {
    constexpr std::array<double, 6> kElRings = {-62.5, -37.5, -12.5, 12.5, 37.5, 62.5};

    // Normalize broadband RMS gain to 1.0 at horizontal frontal reference (el=0, az=0)
    float ref_fir[256]{};
    float ref_itd = 0.0f;
    compute_ear_fir_256(0.0, 0.0, +1, ref_fir, ref_itd);
    double ref_energy = 0.0;
    for (int n = 0; n < 256; ++n) {
        ref_energy += static_cast<double>(ref_fir[n]) * static_cast<double>(ref_fir[n]);
    }
    const double norm_scale = 1.0 / det_sqrt(ref_energy > 1e-18 ? ref_energy : 1.0);

    std::vector<float> fir(72u * 2u * 256u, 0.0f);
    std::vector<float> itd(72u * 2u, 0.0f);

    for (int ei = 0; ei < 6; ++ei) {
        for (int ai = 0; ai < 12; ++ai) {
            const std::size_t d = static_cast<std::size_t>(ei) * 12u + static_cast<std::size_t>(ai);
            const double el_deg = kElRings[static_cast<std::size_t>(ei)];
            const double az_deg = 30.0 * static_cast<double>(ai);
            // Left ear (-X -> ear_sign = -1 -> channel 0), Right ear (+X -> ear_sign = +1 -> channel 1)
            for (int ch = 0; ch < 2; ++ch) {
                const int ear_sign = (ch == 0) ? -1 : +1;
                float raw_taps[256]{};
                float raw_itd = 0.0f;
                compute_ear_fir_256(el_deg, az_deg, ear_sign, raw_taps, raw_itd);
                for (int n = 0; n < 256; ++n) {
                    const float q = static_cast<float>(static_cast<double>(raw_taps[n]) * norm_scale);
                    fir[(d * 2u + static_cast<std::size_t>(ch)) * 256u + static_cast<std::size_t>(n)] =
                        (q == 0.0f) ? 0.0f : q;
                }
                if (raw_itd == 0.0f) raw_itd = 0.0f;
                itd[d * 2u + static_cast<std::size_t>(ch)] = raw_itd;
            }
        }
    }

    std::vector<std::uint8_t> hash_bytes;
    hash_bytes.reserve((fir.size() + itd.size()) * 4u);
    for (float f : fir)
        islwe::append_u32_le(hash_bytes, std::bit_cast<std::uint32_t>(f));
    for (float f : itd)
        islwe::append_u32_le(hash_bytes, std::bit_cast<std::uint32_t>(f));
    const auto digest = islwe::blake3_hash(hash_bytes);

    std::string s = "// Auto-generated by islwe_tablegen (§2.3, §15.2.2) - DO NOT EDIT\n#pragma once\n\n#include "
                    "<cstdint>\n\nnamespace islwe::tables {\n\n";
    s += "struct HrtfTable {\n    float fir[72][2][256];\n    float itd_samples[72][2];\n    std::uint8_t "
         "digest_blake3[32];\n};\n\n";
    s += "inline constexpr HrtfTable kDefaultHrtfTable72 = {\n    {\n";
    for (std::size_t d = 0; d < 72u; ++d) {
        s += "        {\n";
        for (std::size_t ch = 0; ch < 2u; ++ch) {
            s += "            {\n";
            for (std::size_t n = 0; n < 256u; n += 8u) {
                s += "                ";
                for (std::size_t j = 0; j < 8u; ++j) {
                    s += fmt_float(fir[(d * 2u + ch) * 256u + n + j]);
                    if (n + j < 255u) s += (j == 7u) ? "," : ", ";
                }
                s += '\n';
            }
            s += (ch == 0u) ? "            },\n" : "            }\n";
        }
        s += (d < 71u) ? "        },\n" : "        }\n";
    }
    s += "    },\n    {\n";
    for (std::size_t d = 0; d < 72u; ++d) {
        s += "        {" + fmt_float(itd[d * 2u]) + ", " + fmt_float(itd[d * 2u + 1u]) + "}";
        s += (d < 71u) ? ",\n" : "\n";
    }
    s += "    },\n    {\n        ";
    for (std::size_t i = 0; i < 32u; ++i) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "0x%02Xu", static_cast<unsigned int>(digest[i]));
        s += buf;
        if (i < 31u) s += (i == 15u) ? ",\n        " : ", ";
    }
    s += "\n    }\n};\n\n} // namespace islwe::tables\n";
    write_file_checked(out_dir / "islwe" / "tables" / "hrtf_table_72.hpp", s);
}

} // namespace

int main(int argc, char** argv) {
    try {
        islwe::ScopedDeterministicFp fp_guard;
        std::filesystem::path out_dir;
        for (int i = 1; i < argc; ++i) {
            const std::string_view arg = argv[i];
            if (arg == "--out-dir" && i + 1 < argc) {
                out_dir = argv[++i];
            } else {
                std::cerr << "Usage: islwe_tablegen --out-dir <dir>\n";
                return 2;
            }
        }
        if (out_dir.empty()) {
            std::cerr << "ERROR: --out-dir is required\n";
            return 2;
        }

        emit_mc_dc_tables(out_dir);
        emit_blue_noise_64(out_dir);
        emit_hrtf_table_72(out_dir);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "ERROR: %s\n", e.what());
        return 1;
    } catch (...) {
        std::fputs("ERROR: unknown exception\n", stderr);
        return 1;
    }
}
