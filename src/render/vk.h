#pragma once

// Vulkan as the renderer's own files see it. Every call goes through volk,
// which looks functions up in the machine's Vulkan library when the program
// starts, and the memory allocator is told to use those same functions.

// clang-format off
#include <volk.h>

#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 0
#include <vk_mem_alloc.h>
// clang-format on
