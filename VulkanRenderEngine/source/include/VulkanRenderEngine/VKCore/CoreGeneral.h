#pragma once

#include "EngineExport.h"
#include "VulkanInstance.h"
#include "VulkanDevice.h"
#include "VulkanSurface.h"
#include "VulkanSwapchain.h" 


namespace VKCore
{
	HY_ENGINE_API std::vector<vk::SurfaceFormatKHR> GetAvailableSurfaceFormats(VulkanSurface& surface, VulkanDevice& device);
}