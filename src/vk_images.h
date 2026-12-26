#pragma once

#include <vulkan/vulkan.h>

namespace vkutil{
void transition_image(VkCommandBuffer cmd, VkImage image, VkImageLayout currentLayout, VkImageLayout newLayout,VkImageAspectFlags  aspectMask );
void copy_image_to_image(VkCommandBuffer cmd, VkImage source, VkImage destionation, VkExtent2D srcSize, VkExtent2D dstSize);
};

