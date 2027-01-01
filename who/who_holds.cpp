// Preloaded: who holds the memory of the process? Each block from malloc carries the calls that it came from, and every
// five seconds the live bytes of each place are added to the bin of that time. who_holds.txt is written every two minutes.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <link.h>
#include <new>
#include <pthread.h>
#include <thread>

extern "C" {
void* __libc_malloc(std::size_t);
void __libc_free(void*);
void* __libc_memalign(std::size_t, std::size_t);
void* __libc_realloc(void*, std::size_t);
}

namespace {
constexpr int kDeep = 7, kBins = 16;
constexpr std::uint32_t kSites = 1u << 17;
struct Head {
    std::uint32_t magic, site;
    std::uint64_t size_shift; // size << 8 | log2(offset)
};
static_assert(sizeof(Head) == 16);
struct Site {
    std::atomic<std::uint64_t> key{0};
    std::uintptr_t at[kDeep]{};
    std::atomic<std::int64_t> small{0}, big{0}, small_n{0}, big_n{0};
    double small_bin[kBins]{}, big_bin[kBins]{}, count_bin[kBins]{};
};
Site g_sites[kSites];
constexpr std::uint32_t kMagic = 0x51A7E0C5u;
constexpr std::uint64_t kBig = 256u * 1024u;
std::uintptr_t g_exe_lo = ~0ull, g_exe_hi = 0;
std::atomic<bool> g_ready{false};
int g_samples[kBins]{};

struct Stack {
    std::uintptr_t lo, hi;
    bool known, busy;
};
thread_local __attribute__((tls_model("initial-exec"))) Stack t_stack{0, 0, false, false};

void find_stack() {
    t_stack.busy = true;
    pthread_attr_t a;
    if (pthread_getattr_np(pthread_self(), &a) == 0) {
        void* p = nullptr;
        std::size_t n = 0;
        pthread_attr_getstack(&a, &p, &n);
        t_stack.lo = reinterpret_cast<std::uintptr_t>(p);
        t_stack.hi = t_stack.lo + n;
        pthread_attr_destroy(&a);
    }
    t_stack.known = true;
    t_stack.busy = false;
}

bool in_exe(std::uintptr_t a) { return a >= g_exe_lo && a < g_exe_hi; }

std::uint32_t site_of(std::uintptr_t caller, std::uintptr_t frame) {
    std::uintptr_t at[kDeep]{caller};
    int n = 1;
    if (g_ready.load(std::memory_order_relaxed) && in_exe(caller) && !t_stack.busy) {
        if (!t_stack.known) find_stack();
        // `frame` is that of the hook: it holds the caller's own.
        std::uintptr_t f = frame;
        while (n < kDeep) {
            if (f < t_stack.lo || f + 16 > t_stack.hi || (f & 7u)) break;
            const std::uintptr_t up = *reinterpret_cast<std::uintptr_t*>(f);
            if (up <= f || up + 16 > t_stack.hi || (up & 7u)) break;
            const std::uintptr_t ret = *reinterpret_cast<std::uintptr_t*>(up + 8);
            if (!in_exe(ret)) break;
            at[n++] = ret;
            f = up;
        }
    }
    std::uint64_t key = 0x9E3779B97F4A7C15ull;
    for (int i = 0; i < n; ++i) key = (key ^ at[i]) * 0xBF58476D1CE4E5B9ull, key ^= key >> 29;
    if (!key) key = 1;
    for (std::uint32_t i = static_cast<std::uint32_t>(key % (kSites - 1u)) + 1u, k = 0; k < 4096; ++k, i = i % (kSites - 1u) + 1u) {
        std::uint64_t have = g_sites[i].key.load(std::memory_order_acquire);
        if (have == key) return i;
        if (have == 0 && g_sites[i].key.compare_exchange_strong(have, key)) {
            std::memcpy(g_sites[i].at, at, sizeof at);
            return i;
        }
        if (have == key) return i;
    }
    return 0;
}

void* take(std::size_t n, std::size_t align, std::uintptr_t caller, std::uintptr_t frame) {
    unsigned shift = 4;
    while ((std::size_t{1} << shift) < align) ++shift;
    const std::size_t off = std::size_t{1} << shift;
    auto* base = static_cast<char*>(align <= 16 ? __libc_malloc(n + off) : __libc_memalign(align, n + off));
    if (!base) return nullptr;
    char* p = base + off;
    const std::uint32_t s = site_of(caller, frame);
    *reinterpret_cast<Head*>(p - 16) = {kMagic, s, (static_cast<std::uint64_t>(n) << 8) | shift};
    auto& site = g_sites[s];
    (n >= kBig ? site.big : site.small).fetch_add(static_cast<std::int64_t>(n), std::memory_order_relaxed);
    (n >= kBig ? site.big_n : site.small_n).fetch_add(1, std::memory_order_relaxed);
    return p;
}
void give(void* p) {
    if (!p) return;
    auto* h = reinterpret_cast<Head*>(static_cast<char*>(p) - 16);
    if (h->magic != kMagic) {
        __libc_free(p);
        return;
    }
    h->magic = 0;
    const auto n = static_cast<std::int64_t>(h->size_shift >> 8);
    auto& site = g_sites[h->site];
    const bool big = n >= static_cast<std::int64_t>(kBig);
    (big ? site.big : site.small).fetch_sub(n, std::memory_order_relaxed);
    (big ? site.big_n : site.small_n).fetch_sub(1, std::memory_order_relaxed);
    __libc_free(static_cast<char*>(p) - (std::size_t{1} << (h->size_shift & 0xFFu)));
}

void write() {
    FILE* f = std::fopen("who_holds.tmp", "w");
    if (!f) return;
    std::fprintf(f, "samples");
    for (const int n : g_samples) std::fprintf(f, " %d", n);
    std::fprintf(f, "\n");
    for (std::uint32_t i = 0; i < kSites; ++i) {
        auto& s = g_sites[i];
        if (i && !s.key.load()) continue;
        double most = 0;
        for (int b = 0; b < kBins; ++b)
            if (g_samples[b]) most = std::max(most, (s.small_bin[b] + s.big_bin[b]) / g_samples[b]);
        if (most < 2048.0) continue;
        std::fprintf(f, "site");
        for (const auto a : s.at) {
            if (!a) break;
            Dl_info d{};
            if (in_exe(a)) std::fprintf(f, " game+%llx", static_cast<unsigned long long>(a - g_exe_lo));
            else if (dladdr(reinterpret_cast<void*>(a), &d) && d.dli_fname) {
                const char* name = std::strrchr(d.dli_fname, '/');
                std::fprintf(f, " %s+%llx", name ? name + 1 : d.dli_fname, static_cast<unsigned long long>(a - reinterpret_cast<std::uintptr_t>(d.dli_fbase)));
            } else std::fprintf(f, " ?+%llx", static_cast<unsigned long long>(a));
        }
        std::fprintf(f, " |");
        for (int b = 0; b < kBins; ++b)
            if (g_samples[b]) std::fprintf(f, " %.0f/%.0f/%.0f", s.small_bin[b] / g_samples[b], s.big_bin[b] / g_samples[b], s.count_bin[b] / g_samples[b]);
        std::fprintf(f, "\n");
    }
    std::fclose(f);
    std::rename("who_holds.tmp", "who_holds.txt");
}

void watch() {
    const auto t0 = std::chrono::steady_clock::now();
    for (int k = 1;; ++k) {
        std::this_thread::sleep_until(t0 + std::chrono::seconds(5 * k));
        const int b = std::min(kBins - 1, 5 * k / 180); // three minutes each
        ++g_samples[b];
        for (auto& s : g_sites) {
            s.small_bin[b] += static_cast<double>(s.small.load(std::memory_order_relaxed));
            s.big_bin[b] += static_cast<double>(s.big.load(std::memory_order_relaxed));
            s.count_bin[b] += static_cast<double>(s.small_n.load(std::memory_order_relaxed) + s.big_n.load(std::memory_order_relaxed));
        }
        if (k % 24 == 0) write();
    }
}

__attribute__((constructor)) void begin() {
    unsetenv("LD_PRELOAD");
    dl_iterate_phdr([](dl_phdr_info* i, std::size_t, void*) {
        for (int k = 0; k < i->dlpi_phnum; ++k) {
            const auto& h = i->dlpi_phdr[k];
            if (h.p_type != PT_LOAD) continue;
            g_exe_lo = std::min<std::uintptr_t>(g_exe_lo, i->dlpi_addr);
            g_exe_hi = std::max<std::uintptr_t>(g_exe_hi, i->dlpi_addr + h.p_vaddr + h.p_memsz);
        }
        return 1; // the first one is the game
    }, nullptr);
    g_ready = true;
    std::thread(watch).detach();
}
} // namespace

#define HERE reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)), reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0))

extern "C" {
__attribute__((visibility("default"))) void* malloc(std::size_t n) { return take(n, 16, HERE); }
__attribute__((visibility("default"))) void free(void* p) { give(p); }
__attribute__((visibility("default"))) void* calloc(std::size_t a, std::size_t b) {
    std::size_t n = 0;
    if (__builtin_mul_overflow(a, b, &n)) return nullptr;
    void* p = take(n, 16, HERE);
    if (p) std::memset(p, 0, n);
    return p;
}
__attribute__((visibility("default"))) void* memalign(std::size_t a, std::size_t n) { return take(n, a, HERE); }
__attribute__((visibility("default"))) void* aligned_alloc(std::size_t a, std::size_t n) { return take(n, a, HERE); }
__attribute__((visibility("default"))) int posix_memalign(void** out, std::size_t a, std::size_t n) {
    void* p = take(n, a, HERE);
    if (!p) return 12;
    *out = p;
    return 0;
}
__attribute__((visibility("default"))) void* realloc(void* p, std::size_t n) {
    if (!p) return take(n, 16, HERE);
    const auto* h = reinterpret_cast<const Head*>(static_cast<char*>(p) - 16);
    if (h->magic != kMagic) return __libc_realloc(p, n);
    const auto had = static_cast<std::size_t>(h->size_shift >> 8);
    void* q = take(n, 16, HERE);
    if (!q) return nullptr;
    std::memcpy(q, p, had < n ? had : n);
    give(p);
    return q;
}
__attribute__((visibility("default"))) std::size_t malloc_usable_size(void* p) {
    return p ? static_cast<std::size_t>(reinterpret_cast<const Head*>(static_cast<char*>(p) - 16)->size_shift >> 8) : 0;
}
}
#define NEW(...) { void* p = __VA_ARGS__; if (!p) throw std::bad_alloc(); return p; }
void* operator new(std::size_t n) NEW(take(n, 16, HERE))
void* operator new[](std::size_t n) NEW(take(n, 16, HERE))
void* operator new(std::size_t n, std::align_val_t a) NEW(take(n, static_cast<std::size_t>(a), HERE))
void* operator new[](std::size_t n, std::align_val_t a) NEW(take(n, static_cast<std::size_t>(a), HERE))
void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return take(n, 16, HERE); }
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return take(n, 16, HERE); }
void operator delete(void* p) noexcept { give(p); }
void operator delete[](void* p) noexcept { give(p); }
void operator delete(void* p, std::size_t) noexcept { give(p); }
void operator delete[](void* p, std::size_t) noexcept { give(p); }
void operator delete(void* p, std::align_val_t) noexcept { give(p); }
void operator delete[](void* p, std::align_val_t) noexcept { give(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { give(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { give(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { give(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { give(p); }
