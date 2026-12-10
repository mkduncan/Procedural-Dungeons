#ifndef ISLWE_UPG_BACKEND_V1_H
#define ISLWE_UPG_BACKEND_V1_H

#include <stdint.h>
#include <stddef.h>

#if defined(_WIN32)
# if defined(_MSC_VER) || defined(__clang__) || defined(__GNUC__)
#  define UPG_CDECL __cdecl
# else
#  error "Unsupported Windows C/C++ compiler for UPG_BACKEND_V1_H"
# endif
#else
# define UPG_CDECL
#endif

#ifdef __cplusplus
extern "C" {
#endif

struct UpgBackendCapsV1 {
    uint32_t size;
    uint32_t abi_major;
    uint32_t abi_minor;
    uint32_t flags;
};

struct UpgFrameV1 {
    uint32_t size;
    uint32_t width;
    uint32_t height;
    uint32_t flags;
    uint64_t frame_id;
    uint64_t epoch;
    uint64_t color_handle;
    uint64_t depth_handle;
    uint64_t motion_handle;
    uint64_t output_handle;
};

struct UpgBackendV1 {
    uint32_t size;
    uint32_t abi_major;
    uint32_t abi_minor;
    uint32_t reserved; /* Provider MUST zero; host MUST reject nonzero */
    int32_t (UPG_CDECL *query_caps)(struct UpgBackendCapsV1*);
    int32_t (UPG_CDECL *create)(const void* config, uint32_t config_size, void** ctx);
    int32_t (UPG_CDECL *dispatch)(void* ctx, const struct UpgFrameV1* frame);
    void    (UPG_CDECL *destroy)(void* ctx);
};

int32_t UPG_CDECL upg_backend_get_v1(uint32_t host_size, struct UpgBackendV1* out);

#ifdef __cplusplus
}
# define UPG_STATIC_ASSERT(cond, msg) static_assert((cond), msg)
#else
# define UPG_STATIC_ASSERT(cond, msg) _Static_assert((cond), msg)
#endif

/* Strict 64-bit native ABI layout verification across both ISO C11 and ISO C++23 */
UPG_STATIC_ASSERT(sizeof(void*) == 8, "64-bit pointer target required");
UPG_STATIC_ASSERT(sizeof(struct UpgBackendCapsV1) == 16, "UpgBackendCapsV1 size mismatch");
UPG_STATIC_ASSERT(sizeof(struct UpgFrameV1) == 64, "UpgFrameV1 size mismatch");
UPG_STATIC_ASSERT(offsetof(struct UpgFrameV1, frame_id) == 16, "UpgFrameV1::frame_id offset mismatch");
UPG_STATIC_ASSERT(offsetof(struct UpgFrameV1, output_handle) == 56, "UpgFrameV1::output_handle offset mismatch");
UPG_STATIC_ASSERT(offsetof(struct UpgBackendV1, reserved) == 12, "UpgBackendV1::reserved offset mismatch");
UPG_STATIC_ASSERT(offsetof(struct UpgBackendV1, query_caps) == 16, "UpgBackendV1::query_caps offset mismatch");
UPG_STATIC_ASSERT(offsetof(struct UpgBackendV1, create) == 24, "UpgBackendV1::create offset mismatch");
UPG_STATIC_ASSERT(offsetof(struct UpgBackendV1, dispatch) == 32, "UpgBackendV1::dispatch offset mismatch");
UPG_STATIC_ASSERT(offsetof(struct UpgBackendV1, destroy) == 40, "UpgBackendV1::destroy offset mismatch");
UPG_STATIC_ASSERT(sizeof(struct UpgBackendV1) == 48, "UpgBackendV1 size mismatch");

#undef UPG_STATIC_ASSERT
#endif /* ISLWE_UPG_BACKEND_V1_H */
