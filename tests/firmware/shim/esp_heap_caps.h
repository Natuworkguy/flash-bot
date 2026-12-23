#pragma once
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_8BIT 2
inline size_t shimRoom = 200 * 1024;
inline size_t heap_caps_get_free_size(int) { return shimRoom; }
inline size_t heap_caps_get_largest_free_block(int) { return shimRoom; }
