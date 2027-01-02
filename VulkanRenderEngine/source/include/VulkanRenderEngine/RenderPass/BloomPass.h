#pragma once

#include "EngineExport.h"
#include "vkstdafx.h"
#include "VulkanRenderEngine/Base/ComputePipeline.h"

class HY_ENGINE_API BloomPass
{
public:
	BloomPass(
		const std::string& bloomDownSampleShaderPath,
		const std::string& bloomUpSampleShaderPath
	);
	static vk::Format GetFormat();
	static void ConfigureStorage(PipelineConfig& config);
	// Level 0 already contains the extracted highlights. Upsampling adds to it in place.
	void Draw(const std::vector<std::shared_ptr<Texture2D>>& bloomMipBuffers);

private:
	uint32_t _width;
	uint32_t _height;

	ComputePipeline _bloomDownSampleShader;
	ComputePipeline _bloomDownSampleShader_FirstSampler;
	ComputePipeline _bloomUpSampleShader;
};