#pragma once

#include "EngineExport.h"
#include "VulkanRenderEngine/Base/ComputePipeline.h"

constexpr uint32_t Max_Color_Buffer_Count = 10;

class HY_ENGINE_API CombinPass
{
public:
	CombinPass(const std::string& computerShaderPath);
	void Draw(std::shared_ptr<Texture2D>& destColorTexture, std::shared_ptr<Texture2D>& destBrightTexture, const std::vector<std::shared_ptr<Texture2D>>& colorBuffers, float bloomThreshold);

private:
	ComputePipeline _shader;
};
