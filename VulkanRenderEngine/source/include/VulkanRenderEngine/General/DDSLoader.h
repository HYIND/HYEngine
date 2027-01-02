#pragma once
#include "EngineExport.h"
#include "vkstdafx.h"
#include <DirectXTex/DirectXTex.h>
#include <dxgiformat.h>

using namespace DirectX;

struct DDSLoadResult {
	std::vector<uint8_t> data;
	uint32_t width = 0;
	uint32_t height = 0;
	uint32_t depth = 1;			// 3D 体积纹理的层数，2D 纹理恒为 1
	uint32_t arraySize = 1;
	vk::Format format = vk::Format::eUndefined;
	bool valid = false;
};


HY_ENGINE_API VkFormat DXGIToVulkanFormat(DXGI_FORMAT dxgiFormat);	// DXGI 到 Vulkan 格式转换函数
HY_ENGINE_API DXGI_FORMAT VulkanToDXGIFormat(VkFormat vkFormat);		// Vulkan 到 DXGI

HY_ENGINE_API DDSLoadResult LoadDDSFile(const std::string& filepath, vk::Format targetFormat);

// Native uncompressed 2D array, mip 0, tightly packed in layer order.
HY_ENGINE_API DDSLoadResult LoadDDSArrayFile(const std::string& filepath);
