#include <islwe/core/upg_backend_v1.h>

#include <stddef.h>
#include <stdint.h>

static int32_t UPG_CDECL mock_query_caps(struct UpgBackendCapsV1* caps) {
    if (caps == NULL || caps->size != (uint32_t)sizeof(struct UpgBackendCapsV1)) {
        return -1;
    }
    caps->abi_major = 1u;
    caps->abi_minor = 0u;
    caps->flags = 1u;
    return 0;
}

static int32_t UPG_CDECL mock_create(const void* config, uint32_t config_size, void** ctx) {
    (void)config;
    (void)config_size;
    if (ctx == NULL) {
        return -1;
    }
    *ctx = (void*)(uintptr_t)0x1u;
    return 0;
}

static int32_t UPG_CDECL mock_dispatch(void* ctx, const struct UpgFrameV1* frame) {
    if (ctx == NULL || frame == NULL || frame->size != (uint32_t)sizeof(struct UpgFrameV1)) {
        return -1;
    }
    if (frame->flags != 0u || frame->width == 0u || frame->height == 0u) {
        return -1;
    }
    return 0;
}

static void UPG_CDECL mock_destroy(void* ctx) {
    (void)ctx;
}

static int validate_host_backend_table(const struct UpgBackendV1* tbl) {
    if (tbl == NULL || tbl->size != (uint32_t)sizeof(struct UpgBackendV1)) {
        return 1;
    }
    if (tbl->abi_major != 1u || tbl->reserved != 0u) {
        return 2;
    }
    if (tbl->query_caps == NULL || tbl->create == NULL || tbl->dispatch == NULL || tbl->destroy == NULL) {
        return 3;
    }
    return 0;
}

int islwe_test_upg_backend_c11_abi(void) {
    struct UpgBackendV1 tbl = {
        (uint32_t)sizeof(struct UpgBackendV1),
        1u,
        0u,
        0u,
        mock_query_caps,
        mock_create,
        mock_dispatch,
        mock_destroy,
    };
    struct UpgBackendCapsV1 caps = {(uint32_t)sizeof(struct UpgBackendCapsV1), 0u, 0u, 0u};
    struct UpgFrameV1 frame = {
        (uint32_t)sizeof(struct UpgFrameV1), 1920u, 1080u, 0u, 1ULL, 1ULL, 10ULL, 11ULL, 12ULL, 13ULL,
    };
    void* ctx = NULL;

    if (validate_host_backend_table(&tbl) != 0) {
        return 10;
    }
    if (tbl.query_caps(&caps) != 0 || caps.flags != 1u) {
        return 11;
    }
    if (tbl.create(NULL, 0u, &ctx) != 0 || ctx == NULL) {
        return 12;
    }
    if (tbl.dispatch(ctx, &frame) != 0) {
        tbl.destroy(ctx);
        return 13;
    }
    tbl.destroy(ctx);

    /* Host MUST reject nonzero reserved (§14.5) */
    tbl.reserved = 1u;
    if (validate_host_backend_table(&tbl) == 0) {
        return 14;
    }
    return 0;
}
