#pragma once
#include "EngineExport.h"
#include "vkstdafx.h"
#include "VulkanRenderEngine\VKCore\VulkanDevice.h"

namespace VKWrapper
{
	class HY_ENGINE_API VKSemaphore
	{
	public:
		vk::Semaphore GetHandle() const;
		bool IsTimeline() const;
		void Release();

	protected:
		VKSemaphore() = default;

		VKCore::VulkanDevice* _device = nullptr;
		vk::Semaphore _handle = VK_NULL_HANDLE;
		bool _isTimeline = false;
	};

	class HY_ENGINE_API VKBinarySemaphore : public VKSemaphore
	{
	public:
		VKBinarySemaphore(VKCore::VulkanDevice* device);
		VKBinarySemaphore(VKBinarySemaphore&& other) noexcept;
		VKBinarySemaphore& operator=(VKBinarySemaphore&& other) noexcept;
		~VKBinarySemaphore();

		vk::Result Create(VKCore::VulkanDevice* device);
	};

	class HY_ENGINE_API VKTimelineSemaphore : public VKSemaphore
	{
	public:
		VKTimelineSemaphore(VKCore::VulkanDevice* device, const uint64_t initialValue = 0);
		VKTimelineSemaphore(VKTimelineSemaphore&& other) noexcept;
		VKTimelineSemaphore& operator=(VKTimelineSemaphore&& other) noexcept;
		~VKTimelineSemaphore();

		vk::Result Create(VKCore::VulkanDevice* device, const uint64_t initialValue = 0);

		bool Signal(uint64_t signalValue);
		bool Wait(uint64_t targetValue);
	};
}