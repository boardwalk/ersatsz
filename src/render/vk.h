#pragma once

// Vulkan is loaded at run time, by volk. The memory allocator uses volk's
// functions too.
#include <volk.h>

#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 0
#include <vk_mem_alloc.h>
