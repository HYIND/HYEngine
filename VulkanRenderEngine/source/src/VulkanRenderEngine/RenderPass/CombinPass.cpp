#include "vkstdafx.h"
#include "VulkanRenderEngine/RenderPass/CombinPass.h"
#include "VulkanRenderEngine/RenderPass/BloomPass.h"




CombinPass::CombinPass(const std::string& computerShaderPath, bool skipColorOutput)
{

	ComputePipelineConfig config;
	BloomPass::ConfigureStorage(config);
	config.AddDefineMacro("COMBIN_MODE", 0);
	if (skipColorOutput)
		config.AddDefineMacro("SkipColorOutput", 1);
	config.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
	config.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
	config.computePath = computerShaderPath;

	config
		.AddStorageImage(0)
		.AddStorageImage(1)
		.AddUnifromVariableTextureArray(2, 20)
		.AddPushConstant(sizeof(uint32_t) + sizeof(float));

	if (config.Validate())
		_shader.Create(config);
}

void CombinPass::Draw(std::shared_ptr<Texture2D>& destColorTexture, std::shared_ptr<Texture2D>& destBrightTexture, const std::vector<std::shared_ptr<Texture2D>>& colorBuffers, float bloomThreshold, bool writeBright)
{
	if (
		!destColorTexture
		|| !destBrightTexture
		|| destColorTexture->IsEmpty()
		|| destBrightTexture->IsEmpty()
		|| colorBuffers.empty()
		)
		return;

	for (auto& tex : colorBuffers)
		if (!tex) return;

	uint32_t width = destColorTexture->GetWidth();
	uint32_t height = destColorTexture->GetHeight();

	auto cmd = VKCONTEXT->GetCommandBuffer();

	ComputeBindingRecord _binding;
	_binding.SetStorageImage(destColorTexture, vk::ImageAspectFlagBits::eColor, 0);
	_binding.SetStorageImage(destBrightTexture, vk::ImageAspectFlagBits::eColor, 1);
	_binding.SetUniformTextureArray(colorBuffers, vk::ImageAspectFlagBits::eColor, 2);

	struct PushConstants { uint32_t inputMapCount; float bloomThreshold; };
	PushConstants pushConstants{ std::min(Max_Color_Buffer_Count, (uint32_t)colorBuffers.size()), writeBright ? std::max(0.0f, bloomThreshold) : -1.0f };

	_shader.Bind(cmd, _binding);
	_shader.SetPushConstants(cmd, &pushConstants, sizeof(pushConstants));

	cmd->dispatch((width + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X, (height + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y, 1);

	cmd->SubmitNowAndWait();
}

