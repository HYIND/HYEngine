#pragma once

#include "EngineExport.h"
#include "VulkanRenderEngine/Base/ComputePipeline.h"

constexpr uint32_t Max_Color_Buffer_Count = 10;

class HY_ENGINE_API CombinPass
{
public:
	// skipColorOutput：只写亮部缓冲（给 Bloom 用，输入换成 TAA 解算后的颜色），不写 destColorTexture
	CombinPass(const std::string& computerShaderPath, bool skipColorOutput = false);
	void Draw(std::shared_ptr<Texture2D>& destColorTexture, std::shared_ptr<Texture2D>& destBrightTexture, const std::vector<std::shared_ptr<Texture2D>>& colorBuffers, float bloomThreshold, bool writeBright = true);

private:
	ComputePipeline _shader;
};
