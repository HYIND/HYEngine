#pragma once

#include "EngineExport.h"
#include "vkstdafx.h"
#include "./BaseVKImage.h"

namespace VKWrapper {

	HY_ENGINE_API void PrintFormatSupport(vk::PhysicalDevice physicalDevice, vk::Format format);

	class HY_ENGINE_API VmaImage :public BaseVKImage
	{

	public:
		VmaImage() = default;
		virtual ~VmaImage();

		VmaImage(const VmaImage&) = delete;
		VmaImage& operator=(const VmaImage&) = delete;

		bool Create2D(VKCore::VulkanDevice* device, vk::Format format, vk::Extent2D size, uint32_t mipLevels, uint32_t layerCount, bool cpuAccess = false);
		bool Create3D(VKCore::VulkanDevice* device, vk::Format format, vk::Extent3D size, uint32_t mipLevels, bool cpuAccess = false);
		bool Create(VKCore::VulkanDevice* device, const vk::ImageCreateInfo& imageInfo, const VmaAllocationCreateInfo& allocInfo);
		virtual void Release();

	private:
		VmaAllocator m_allocator = VK_NULL_HANDLE;
		VmaAllocation m_allocation = VK_NULL_HANDLE;
	};

} // namespace VKWrapper
