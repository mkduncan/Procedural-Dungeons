#pragma once

#include <array>
#include <atomic>
#include <cfenv>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#if defined(_M_X64) || defined(__x86_64__)
#include <xmmintrin.h>
#endif

#ifndef ISLWE_VERSION_STRING
#error "ISLWE_VERSION_STRING must be provided by CMake project(ISLWE VERSION ...)"
#endif
#if !defined(ISLWE_VERSION_MAJOR) || !defined(ISLWE_VERSION_MINOR) || !defined(ISLWE_VERSION_PATCH)
#error "ISLWE_VERSION_MAJOR/MINOR/PATCH must be provided by CMake project(ISLWE VERSION ...)"
#endif

namespace islwe {

inline constexpr std::string_view kEngineVersion = ISLWE_VERSION_STRING;
inline constexpr int kEngineVersionMajor = ISLWE_VERSION_MAJOR;
inline constexpr int kEngineVersionMinor = ISLWE_VERSION_MINOR;
inline constexpr int kEngineVersionPatch = ISLWE_VERSION_PATCH;

// Strict 4-Stage Claim-Honesty Ladder (§1.1)
enum class MaturityStage : std::uint8_t {
    SpecificationClosed = 0,
    ImplementationComplete = 1,
    ConformancePassing = 2,
    CommercialAccepted = 3,
};

inline constexpr MaturityStage kCurrentMaturityStage = MaturityStage::SpecificationClosed;

[[nodiscard]] constexpr const char* maturity_stage_name(MaturityStage stage) noexcept {
    switch (stage) {
    case MaturityStage::SpecificationClosed:
        return "SpecificationClosed";
    case MaturityStage::ImplementationComplete:
        return "ImplementationComplete";
    case MaturityStage::ConformancePassing:
        return "ConformancePassing";
    case MaturityStage::CommercialAccepted:
        return "CommercialAccepted";
    }
    return "SpecificationClosed";
}

// Determinism classes (§1.3)
enum class DeterminismClass : std::uint8_t {
    AuthoritativeBitStable = 1,
    AuthoritativeSemantic = 2,
    LocalPhysical = 3,
    DerivedCache = 4,
    CosmeticNondeterministic = 5,
};

[[nodiscard]] constexpr const char* determinism_class_name(DeterminismClass dc) noexcept {
    switch (dc) {
    case DeterminismClass::AuthoritativeBitStable:
        return "AuthoritativeBitStable";
    case DeterminismClass::AuthoritativeSemantic:
        return "AuthoritativeSemantic";
    case DeterminismClass::LocalPhysical:
        return "LocalPhysical";
    case DeterminismClass::DerivedCache:
        return "DerivedCache";
    case DeterminismClass::CosmeticNondeterministic:
        return "CosmeticNondeterministic";
    }
    return "AuthoritativeBitStable";
}

// Operating profiles (§1.3)
enum class OperatingProfile : std::uint8_t {
    ULive = 0,
    UBounded = 1,
    UCine = 2,
    ULab = 3,
};

[[nodiscard]] constexpr const char* operating_profile_name(OperatingProfile profile) noexcept {
    switch (profile) {
    case OperatingProfile::ULive:
        return "U-LIVE";
    case OperatingProfile::UBounded:
        return "U-BOUNDED";
    case OperatingProfile::UCine:
        return "U-CINE";
    case OperatingProfile::ULab:
        return "U-LAB";
    }
    return "U-LIVE";
}

// Hardware capability tiers A0..A4 (§1.3)
enum class HardwareTier : std::uint8_t {
    A0 = 0,
    A1 = 1,
    A2 = 2,
    A3 = 3,
    A4 = 4,
};

struct HardwareTierBudget {
    HardwareTier tier{HardwareTier::A1};
    std::uint32_t output_width{1920};
    std::uint32_t output_height{1080};
    std::uint16_t min_scale_q8{172}; // ~0.67x
    std::uint16_t max_scale_q8{256}; // 1.00x
    std::uint32_t target_hz{60};     // 0 = non-real-time offline batch (A4)
    std::uint32_t target_frame_us{16667};
    std::uint64_t ram_soft_cap_mib{8192};
    std::uint64_t vram_soft_cap_mib{5120};
    bool has_rt_pipeline{false};
    bool has_f3_apic_presentation{false};
    std::uint32_t max_cached_chunk_meshes{96};
    std::uint32_t max_cached_chunk_plans{320};
};

[[nodiscard]] constexpr const char* hardware_tier_name(HardwareTier tier) noexcept {
    switch (tier) {
    case HardwareTier::A0:
        return "A0";
    case HardwareTier::A1:
        return "A1";
    case HardwareTier::A2:
        return "A2";
    case HardwareTier::A3:
        return "A3";
    case HardwareTier::A4:
        return "A4";
    }
    return "A1";
}

[[nodiscard]] constexpr HardwareTierBudget hardware_tier_budget(HardwareTier tier) noexcept {
    switch (tier) {
    case HardwareTier::A0:
        return HardwareTierBudget{HardwareTier::A0, 1280u,   720u,  172u,  256u, 30u, 33333u,
                                  4096ull,          1536ull, false, false, 48u,  256u};
    case HardwareTier::A1:
        return HardwareTierBudget{HardwareTier::A1, 1920u,   1080u, 172u,  256u, 60u, 16667u,
                                  8192ull,          5120ull, false, false, 96u,  320u};
    case HardwareTier::A2:
        return HardwareTierBudget{HardwareTier::A2, 2560u,   1440u, 172u, 256u, 60u, 16667u,
                                  12288ull,         8192ull, true,  true, 160u, 512u};
    case HardwareTier::A3:
        return HardwareTierBudget{HardwareTier::A3, 3840u,    2160u, 128u, 192u, 30u, 33333u,
                                  20480ull,         14336ull, true,  true, 256u, 768u};
    case HardwareTier::A4:
        return HardwareTierBudget{
            HardwareTier::A4, 3840u, 2160u, 256u, 256u, 0u, 0u, 0ull, 0ull, true, true, 256u, 768u};
    }
    return HardwareTierBudget{};
}

enum class StatusCode : std::uint8_t {
    Ok = 0,
    InvalidArgument = 1,
    OutOfRange = 2,
    Overflow = 3,
    NotFound = 4,
    AlreadyExists = 5,
    Cancelled = 6,
    CorruptedData = 7,
    Unsupported = 8,
    Unavailable = 9,
    MissingDependency = 10,
    BackendFailure = 11,
};

struct Status {
    StatusCode code{StatusCode::Ok};
    const char* message{""};
    [[nodiscard]] constexpr bool ok() const noexcept { return code == StatusCode::Ok; }
};
inline constexpr Status kStatusOk{StatusCode::Ok, ""};

enum class FailureKind : std::uint8_t {
    None = 0,
    InputValidation = 1,
    Overflow = 2,
    ParserBound = 3,
    Utf8Invalid = 4,
    SchemaMismatch = 5,
    ChecksumMismatch = 6,
    Cancelled = 7,
    ResourceExhausted = 8,
    UnsatisfiableConstraint = 9,
    StaleSnapshot = 10,
    DeviceLost = 11,
    SpecAmbiguity = 12,
    InternalInvariant = 13,
};

struct Error {
    FailureKind kind{FailureKind::InternalInvariant};
    std::string code;
    std::string message;
};

template <typename T> using Result = std::expected<T, Error>;

// Structured SpecAmbiguity STOP gate record (§1.1)
struct SpecAmbiguity {
    std::string spec_id{"ISLWE-MONO-SPEC-3.0 (version 3.0.21)"};
    std::string section_anchor;
    std::string unresolved_decision;
    std::vector<std::string> candidate_interpretations;
    std::vector<std::string> invariants_at_risk;
};

[[nodiscard]] inline Error make_spec_ambiguity_error(const SpecAmbiguity& rec) {
    return Error{FailureKind::SpecAmbiguity, "SPEC_AMBIGUITY", rec.section_anchor + ": " + rec.unresolved_decision};
}

class CancellationToken {
public:
    void request_stop() noexcept { stopped_.store(true, std::memory_order_relaxed); }
    [[nodiscard]] bool stop_requested() const noexcept { return stopped_.load(std::memory_order_relaxed); }

private:
    std::atomic<bool> stopped_{false};
};

// Canonical 128-bit Stable Identity (lexicographically ordered by hi, then lo).
struct StableId {
    std::uint64_t hi{};
    std::uint64_t lo{};
    [[nodiscard]] constexpr std::uint64_t high() const noexcept { return hi; }
    [[nodiscard]] constexpr std::uint64_t low() const noexcept { return lo; }
    [[nodiscard]] constexpr bool is_null() const noexcept { return hi == 0 && lo == 0; }
    friend constexpr bool operator==(StableId, StableId) noexcept = default;
    friend constexpr auto operator<=>(StableId, StableId) noexcept = default;
};

using ObjectId = StableId;
using WorldId = StableId;
using BranchId = StableId;
using ProvinceId = StableId;
using RegionId = StableId;
using DistrictId = StableId;
using Blake3Hash = std::array<std::uint8_t, 32>;
using Seed128 = std::array<std::uint8_t, 16>;
using WorldKey = std::array<std::uint8_t, 32>;

inline constexpr std::int64_t kWorldTicksPerSecond = 120'000LL;
inline constexpr std::int64_t kTicksPerMillisecond = 120LL;    // Exact V2 1ms -> V3 tick conversion multiplier
inline constexpr std::int64_t kPhysicsStepTicks60Hz = 2'000LL; // Exact 16.666... ms
inline constexpr std::int64_t kEnvStepTicks20Hz = 6'000LL;     // Exact 50.0 ms

struct UnitRatioU16 {
    std::uint16_t raw{}; // [0, 65535] -> raw / 65535
    [[nodiscard]] constexpr double to_double() const noexcept { return static_cast<double>(raw) / 65535.0; }
    friend constexpr bool operator==(UnitRatioU16, UnitRatioU16) noexcept = default;
    friend constexpr auto operator<=>(UnitRatioU16, UnitRatioU16) noexcept = default;
};

struct WorldTime {
    std::int64_t ticks{}; // 1 tick = 1/120,000 s (120 kHz, 1 ms = 120 ticks)
    friend constexpr bool operator==(WorldTime, WorldTime) noexcept = default;
    friend constexpr auto operator<=>(WorldTime, WorldTime) noexcept = default;
};

struct WorldDuration {
    std::int64_t ticks{};
    friend constexpr bool operator==(WorldDuration, WorldDuration) noexcept = default;
    friend constexpr auto operator<=>(WorldDuration, WorldDuration) noexcept = default;
};

[[nodiscard]] constexpr WorldTime advance_world_time(WorldTime t, WorldDuration dt) noexcept {
    return WorldTime{t.ticks + dt.ticks};
}

[[nodiscard]] constexpr WorldDuration elapsed_world_duration(WorldTime from, WorldTime to) noexcept {
    return WorldDuration{to.ticks - from.ticks};
}

struct GeologicAgeYears {
    std::int64_t years_before_present{};
    friend constexpr bool operator==(GeologicAgeYears, GeologicAgeYears) noexcept = default;
    friend constexpr auto operator<=>(GeologicAgeYears, GeologicAgeYears) noexcept = default;
};

struct EventId {
    WorldId world;
    BranchId branch;
    std::uint64_t sequence{};
    friend constexpr bool operator==(EventId, EventId) noexcept = default;
    friend constexpr auto operator<=>(EventId, EventId) noexcept = default;
};

// RAII hardware FP determinism guard (§2.1): forces FE_TONEAREST and clears FTZ/DAZ/FZ.
struct ScopedDeterministicFp {
    int prev_round{FE_TONEAREST};
    std::uint32_t prev_arch_fp_ctrl{};

    ScopedDeterministicFp() noexcept {
        prev_round = std::fegetround();
        if (prev_round != FE_TONEAREST) {
            (void)std::fesetround(FE_TONEAREST);
        }
#if defined(_M_X64) || defined(__x86_64__)
        prev_arch_fp_ctrl = static_cast<std::uint32_t>(_mm_getcsr());
        // Clear bit 15 (FTZ) and bit 6 (DAZ), keep rounding bits 14:13 = 00 (round-to-nearest-even)
        constexpr unsigned int kClearMask = (1u << 15) | (1u << 6) | (3u << 13);
        if ((prev_arch_fp_ctrl & kClearMask) != 0u) {
            _mm_setcsr(static_cast<unsigned int>(prev_arch_fp_ctrl) & ~kClearMask);
        }
#elif defined(__aarch64__)
        std::uint64_t fpcr = 0;
        __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
        prev_arch_fp_ctrl = static_cast<std::uint32_t>(fpcr & 0xFFFFFFFFull);
        // Clear bit 24 (FZ) and bits 23:22 (RMode = 00 RN)
        constexpr std::uint64_t kMask = (1ull << 24) | (3ull << 22);
        if ((fpcr & kMask) != 0ull) {
            fpcr &= ~kMask;
            __asm__ volatile("msr fpcr, %0" ::"r"(fpcr));
        }
#endif
    }

    ~ScopedDeterministicFp() noexcept {
#if defined(_M_X64) || defined(__x86_64__)
        constexpr unsigned int kClearMask = (1u << 15) | (1u << 6) | (3u << 13);
        const unsigned int cur_mxcsr = _mm_getcsr();
        if (((cur_mxcsr ^ static_cast<unsigned int>(prev_arch_fp_ctrl)) & kClearMask) != 0u) {
            _mm_setcsr((cur_mxcsr & ~kClearMask) | (static_cast<unsigned int>(prev_arch_fp_ctrl) & kClearMask));
        }
#elif defined(__aarch64__)
        std::uint64_t fpcr = 0;
        __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
        constexpr std::uint64_t kMask = (1ull << 24) | (3ull << 22);
        if (((fpcr ^ static_cast<std::uint64_t>(prev_arch_fp_ctrl)) & kMask) != 0ull) {
            fpcr = (fpcr & ~kMask) | (static_cast<std::uint64_t>(prev_arch_fp_ctrl) & kMask);
            __asm__ volatile("msr fpcr, %0" ::"r"(fpcr));
        }
#endif
        if (prev_round >= 0 && std::fegetround() != prev_round) {
            (void)std::fesetround(prev_round);
        }
    }

    ScopedDeterministicFp(const ScopedDeterministicFp&) = delete;
    ScopedDeterministicFp& operator=(const ScopedDeterministicFp&) = delete;
};

// Returns true iff FE_TONEAREST is active and hardware FTZ/DAZ/FZ bits are cleared (§2.1, §2.3)
[[nodiscard]] inline bool is_deterministic_fp_env_active() noexcept {
    if (std::fegetround() != FE_TONEAREST) return false;
#if defined(_M_X64) || defined(__x86_64__)
    const unsigned int mxcsr = _mm_getcsr();
    constexpr unsigned int kMask = (1u << 15) | (1u << 6) | (3u << 13);
    if ((mxcsr & kMask) != 0u) return false;
#elif defined(__aarch64__)
    std::uint64_t fpcr = 0;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
    if ((fpcr & ((1ull << 24) | (3ull << 22))) != 0ull) return false;
#endif
    return true;
}

// Explicit two's-complement little-endian encoding/decoding (§3.1)
constexpr void encode_u16_le(std::uint8_t* dst, std::uint16_t v) noexcept {
    dst[0] = static_cast<std::uint8_t>(v & 0xFFu);
    dst[1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
}

constexpr void encode_u32_le(std::uint8_t* dst, std::uint32_t v) noexcept {
    dst[0] = static_cast<std::uint8_t>(v & 0xFFu);
    dst[1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
    dst[2] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
    dst[3] = static_cast<std::uint8_t>((v >> 24) & 0xFFu);
}

constexpr void encode_u64_le(std::uint8_t* dst, std::uint64_t v) noexcept {
    for (int i = 0; i < 8; ++i) {
        dst[i] = static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFull);
    }
}

constexpr void encode_i32_le(std::uint8_t* dst, std::int32_t v) noexcept {
    encode_u32_le(dst, static_cast<std::uint32_t>(v));
}

constexpr void encode_i64_le(std::uint8_t* dst, std::int64_t v) noexcept {
    encode_u64_le(dst, static_cast<std::uint64_t>(v));
}

constexpr std::uint16_t decode_u16_le(const std::uint8_t* src) noexcept {
    return static_cast<std::uint16_t>(static_cast<std::uint16_t>(src[0]) | (static_cast<std::uint16_t>(src[1]) << 8));
}

constexpr std::uint32_t decode_u32_le(const std::uint8_t* src) noexcept {
    return static_cast<std::uint32_t>(src[0]) | (static_cast<std::uint32_t>(src[1]) << 8) |
           (static_cast<std::uint32_t>(src[2]) << 16) | (static_cast<std::uint32_t>(src[3]) << 24);
}

constexpr std::uint64_t decode_u64_le(const std::uint8_t* src) noexcept {
    std::uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v |= static_cast<std::uint64_t>(src[i]) << (i * 8);
    }
    return v;
}

constexpr std::int32_t decode_i32_le(const std::uint8_t* src) noexcept {
    return static_cast<std::int32_t>(decode_u32_le(src));
}

constexpr std::int64_t decode_i64_le(const std::uint8_t* src) noexcept {
    return static_cast<std::int64_t>(decode_u64_le(src));
}

constexpr void encode_stable_id_le(std::uint8_t* dst, StableId id) noexcept {
    encode_u64_le(dst, id.hi);
    encode_u64_le(dst + 8, id.lo);
}

constexpr StableId decode_stable_id_le(const std::uint8_t* src) noexcept {
    return StableId{decode_u64_le(src), decode_u64_le(src + 8)};
}

inline void append_u16_le(std::vector<std::uint8_t>& out, std::uint16_t v) {
    std::uint8_t b[2];
    encode_u16_le(b, v);
    out.insert(out.end(), b, b + 2);
}

inline void append_u32_le(std::vector<std::uint8_t>& out, std::uint32_t v) {
    std::uint8_t b[4];
    encode_u32_le(b, v);
    out.insert(out.end(), b, b + 4);
}

inline void append_u64_le(std::vector<std::uint8_t>& out, std::uint64_t v) {
    std::uint8_t b[8];
    encode_u64_le(b, v);
    out.insert(out.end(), b, b + 8);
}

inline void append_i32_le(std::vector<std::uint8_t>& out, std::int32_t v) {
    append_u32_le(out, static_cast<std::uint32_t>(v));
}

inline void append_i64_le(std::vector<std::uint8_t>& out, std::int64_t v) {
    append_u64_le(out, static_cast<std::uint64_t>(v));
}

inline void append_stable_id_le(std::vector<std::uint8_t>& out, StableId id) {
    append_u64_le(out, id.hi);
    append_u64_le(out, id.lo);
}

inline std::string hex_encode(std::span<const std::uint8_t> bytes) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (std::uint8_t b : bytes) {
        out.push_back(kHex[(b >> 4) & 0x0Fu]);
        out.push_back(kHex[b & 0x0Fu]);
    }
    return out;
}

inline Result<std::vector<std::uint8_t>> hex_decode(std::string_view hex) {
    if ((hex.size() & 1u) != 0) {
        return std::unexpected(Error{FailureKind::InputValidation, "hex_decode", "odd hex length"});
    }
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    std::vector<std::uint8_t> out;
    out.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        const int hi = nibble(hex[i]);
        const int lo = nibble(hex[i + 1]);
        if (hi < 0 || lo < 0) {
            return std::unexpected(Error{FailureKind::InputValidation, "hex_decode", "invalid hex char"});
        }
        out.push_back(static_cast<std::uint8_t>((hi << 4) | lo));
    }
    return out;
}

inline Seed128 seed128_from_u64(std::uint64_t hi, std::uint64_t lo) noexcept {
    Seed128 s{};
    encode_u64_le(s.data(), hi);
    encode_u64_le(s.data() + 8, lo);
    return s;
}

} // namespace islwe
