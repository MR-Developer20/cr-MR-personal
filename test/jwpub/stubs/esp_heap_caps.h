#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>

// Unlike the zip_file stub, reports a settable heap: the reader checks it before a large reserve.
inline constexpr uint32_t MALLOC_CAP_8BIT = 1;
inline constexpr uint32_t MALLOC_CAP_INTERNAL = 2;
inline constexpr uint32_t MALLOC_CAP_SPIRAM = 4;
inline constexpr uint32_t MALLOC_CAP_DEFAULT = 8;
namespace fake {
inline size_t freeHeap = 128 * 1024;
}
inline size_t heap_caps_get_free_size(uint32_t) { return fake::freeHeap; }
inline size_t heap_caps_get_total_size(uint32_t) { return fake::freeHeap; }
inline size_t heap_caps_get_minimum_free_size(uint32_t) { return fake::freeHeap; }
inline size_t heap_caps_get_largest_free_block(uint32_t) { return fake::freeHeap; }
inline void* heap_caps_malloc(size_t bytes, uint32_t) { return std::malloc(bytes); }
inline void heap_caps_free(void* ptr) { std::free(ptr); }
