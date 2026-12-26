#include "vkstdafx.h"
#include "VulkanRenderEngine/RenderPass/FxaaPass.h"

namespace
{
	// 16 字节对齐，和两个 fxaa 着色器里的 push_constant 块布局一致。
	struct alignas(16) FxaaPushConstants
	{
		float edgeThreshold = 0.125f;
		float edgeThresholdMin = 0.0312f;
		float subpix = 0.0f;		// High 档使用；Low 档忽略
		float padding0 = 0.0f;
	};

	void CreateFxaaPipeline(ComputePipeline& shader, const std::string& computeShaderPath)
	{
		ComputePipelineConfig config;
		config.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
		config.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
		config.computePath = computeShaderPath;

		config
			.AddStorageImage(0)
			.AddUnifromTexture(1)
			.AddPushConstant(sizeof(FxaaPushConstants));

		if (config.Validate())
			shader.Create(config);
	}
}

FxaaPass::FxaaPass(const std::string& lowShaderPath, const std::string& highShaderPath)
{
	CreateFxaaPipeline(_lowShader, lowShaderPath);
	CreateFxaaPipeline(_highShader, highShaderPath);
}

void FxaaPass::Draw(
	const std::shared_ptr<Texture2D>& outPut,
	const std::shared_ptr<Texture2D>& colorBuffer,
	Quality quality
)
{
	if (!outPut || outPut->IsEmpty() || !colorBuffer || colorBuffer->IsEmpty())
		return;

	ComputePipeline& shader = (quality == Quality::High) ? _highShader : _lowShader;
	if (!shader.IsValid())
		return;
	if (outPut->GetWidth() != colorBuffer->GetWidth() || outPut->GetHeight() != colorBuffer->GetHeight())
		return;

	const uint32_t width = outPut->GetWidth();
	const uint32_t height = outPut->GetHeight();

	FxaaPushConstants params;
	if (quality == Quality::High)
	{
		// FXAA 3.11 Quality 默认参数
		params.edgeThreshold = 0.166f;
		params.edgeThresholdMin = 0.0833f;
		params.subpix = 0.75f;
	}
	else
	{
		// Console 版默认参数
		params.edgeThreshold = 0.125f;
		params.edgeThresholdMin = 0.0312f;
		params.subpix = 0.0f;
	}

	ComputeBindingRecord binding;
	binding.SetStorageImage(outPut, vk::ImageAspectFlagBits::eColor, 0);
	binding.SetUniformTexture(colorBuffer, vk::ImageAspectFlagBits::eColor, 1);

	auto cmd = VKCONTEXT->GetCommandBuffer();
	shader.Bind(cmd, binding);
	shader.SetPushConstants(cmd, &params, sizeof(params));
	cmd->dispatch(
		(width + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X,
		(height + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y,
		1);
	cmd->SubmitNowAndWait();
}
