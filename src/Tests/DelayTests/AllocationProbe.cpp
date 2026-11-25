#include "AllocationProbe.h"

#include <atomic>
#include <cstdlib>
#include <new>

namespace {

std::atomic<bool> g_probeActive{false};
std::atomic<long long> g_allocationCount{0};

void* allocateTracked(std::size_t size) {
    if (g_probeActive.load(std::memory_order_relaxed)) {
        g_allocationCount.fetch_add(1, std::memory_order_relaxed);
    }

    void* memory = std::malloc(size == 0 ? 1 : size);
    if (memory == nullptr) {
        throw std::bad_alloc();
    }
    return memory;
}

} // namespace

namespace test {

void beginAllocationProbe() {
    g_allocationCount.store(0, std::memory_order_relaxed);
    g_probeActive.store(true, std::memory_order_relaxed);
}

std::size_t endAllocationProbe() {
    g_probeActive.store(false, std::memory_order_relaxed);
    return static_cast<std::size_t>(g_allocationCount.load(std::memory_order_relaxed));
}

} // namespace test

// Only the four replacements that are actually required. The library versions of
// the nothrow and sized forms forward to these, so they are counted without
// declaring extra overloads.
//
// Not tracked: over-aligned allocations (operator new with align_val_t). No type
// in the engine currently asks for alignment beyond the default.
void* operator new(std::size_t size) {
    return allocateTracked(size);
}

void* operator new[](std::size_t size) {
    return allocateTracked(size);
}

void operator delete(void* memory) noexcept {
    std::free(memory);
}

void operator delete[](void* memory) noexcept {
    std::free(memory);
}
