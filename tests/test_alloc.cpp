// Counts every global allocation in this test binary so we can prove that render() (and the control setters)
// never allocate. All replaceable forms of operator new/delete are overridden.
#include "test_util.h"

#include <atomic>
#include <cstdlib>
#include <new>
#if defined(_WIN32)
#include <malloc.h>   // _aligned_malloc / _aligned_free
#endif

namespace {
std::atomic<long> g_allocs{0};

void* allocBytes(std::size_t n) {
    g_allocs.fetch_add(1, std::memory_order_relaxed);
    return std::malloc(n ? n : 1);
}
void* allocAligned(std::size_t n, std::size_t align) {
    g_allocs.fetch_add(1, std::memory_order_relaxed);
    if (align < sizeof(void*)) align = sizeof(void*);
#if defined(_WIN32)
    return _aligned_malloc(n ? n : 1, align);
#else
    void* p = nullptr;
    if (posix_memalign(&p, align, n ? n : 1) != 0) return nullptr;
    return p;
#endif
}
void freeAligned(void* p) {
#if defined(_WIN32)
    _aligned_free(p);
#else
    std::free(p);
#endif
}
}  // namespace

void* operator new(std::size_t n) { void* p = allocBytes(n); if (!p) throw std::bad_alloc(); return p; }
void* operator new[](std::size_t n) { void* p = allocBytes(n); if (!p) throw std::bad_alloc(); return p; }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return allocBytes(n); }
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return allocBytes(n); }
void* operator new(std::size_t n, std::align_val_t a) { void* p = allocAligned(n, (std::size_t)a); if (!p) throw std::bad_alloc(); return p; }
void* operator new[](std::size_t n, std::align_val_t a) { void* p = allocAligned(n, (std::size_t)a); if (!p) throw std::bad_alloc(); return p; }
void* operator new(std::size_t n, std::align_val_t a, const std::nothrow_t&) noexcept { return allocAligned(n, (std::size_t)a); }
void* operator new[](std::size_t n, std::align_val_t a, const std::nothrow_t&) noexcept { return allocAligned(n, (std::size_t)a); }

void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t) noexcept { freeAligned(p); }
void operator delete[](void* p, std::align_val_t) noexcept { freeAligned(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { freeAligned(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { freeAligned(p); }
void operator delete(void* p, std::align_val_t, const std::nothrow_t&) noexcept { freeAligned(p); }
void operator delete[](void* p, std::align_val_t, const std::nothrow_t&) noexcept { freeAligned(p); }

using namespace tu;

TEST_CASE("allocation hook counts (sanity check of the test itself)") {
    const long before = g_allocs.load();
    auto* v = new std::vector<int>(100);
    delete v;
    CHECK(g_allocs.load() > before);
}

TEST_CASE("render() and the control setters never allocate") {
    auto* sp = new Synth(kFs, 777u);   // heap: the synth is large
    Synth& s = *sp;
    std::vector<float> buf(2 * 480);
    s.setThunderAuto(true);
    renderSeconds(s, 0.1f);

    long total = 0;
    auto counted = [&](auto&& fn) { long b = g_allocs.load(); fn(); total += g_allocs.load() - b; };

    for (int pi = 0; pi < storm::kNumPresets; ++pi) {
        INFO("preset " << std::string(storm::presetName(presetAt(pi))));
        const long b0 = g_allocs.load();
        counted([&] { s.setPreset(presetAt(pi), 1.0f, 0.2f); });
        counted([&] { s.triggerThunder(0.2f, -0.5f); });
        counted([&] { s.setMuffle(0.7f, 0.1f); s.setDuck(0.3f, 0.1f); s.setStereoWidth(1.4f); s.setMasterGain(3.0f); });
        counted([&] { s.setMacro(Macro::RainIntensity, 0.8f); s.setParam(Param::WindFreq, 900.0f); });
        // 3 s through a morph, with thunder and muffle active
        for (int b = 0; b < 300; ++b) {
            if (b == 100) s.triggerThunder(0.9f, 0.3f);
            if (b == 150) s.setMuffle(0.0f, 0.1f);
            counted([&] { s.render(buf.data(), 480); });
        }
        counted([&] { s.setDuck(0.0f, 0.1f); s.setMasterGain(1.0f); s.setStereoWidth(1.0f); });
        CHECK(g_allocs.load() - b0 == 0);
    }
    // odd block sizes and a zero-length call
    counted([&] { s.render(buf.data(), 1); s.render(buf.data(), 63); s.render(buf.data(), 65); s.render(buf.data(), 0); });
    counted([&] { s.discardTransientEvents(); s.reset(); });
    CHECK(total == 0);
    delete sp;
}
