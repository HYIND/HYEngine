#include "vkstdafx.h"
#include "VulkanRenderEngine/RenderPass/BloomPass.h"
#include "VulkanRenderEngine/VKContext.h"

vk::Format BloomPass::GetFormat()
{
	// Highlights are non-negative RGB. Both extraction and mip filters use storage images.
	static const auto format = [] {
		const auto device = VKCONTEXT->GetDevice()->GetPhysicalDevice();
		const auto packed = vk::Format::eB10G11R11UfloatPack32;
		const auto features = device.getFormatProperties(packed).optimalTilingFeatures;
		const auto required = vk::FormatFeatureFlagBits::eStorageImage
			| vk::FormatFeatureFlagBits::eSampledImage | vk::FormatFeatureFlagBits::eSampledImageFilterLinear;
		return device.getFeatures().shaderStorageImageExtendedFormats && (features & required) == required
			? packed : vk::Format::eR16G16B16A16Sfloat;
	}();
	return format;
}

void BloomPass::ConfigureStorage(PipelineConfig& config)
{
	config.AddDefineMacro("BLOOM_FORMAT", std::string(GetFormat() == vk::Format::eB10G11R11UfloatPack32
		? "r11f_g11f_b10f" : "rgba16f"));
}

std::array<float, 5> s_weight = {
	1.f / 16.f,
	4.f / 16.f,
	6.f / 16.f,
	4.f / 16.f,
	1.f / 16.f
};

//const std::array<float, 9> s_weight = {
//	1.f,
//	1.f,
//	1.f,
//	1.f,
//	1.f,
//	1.f,
//	1.f,
//	1.f,
//	1.f
//};

//const std::array<float, 9> s_weight = {
//	0.02763055f,
//	0.06628225f,
//	0.12383154f,
//	0.18017382f,
//	0.20416369f,
//	0.18017382f,
//	0.12383154f,
//	0.06628225f,
//	0.02763055f
//};

struct alignas(16) Weight
{
	float value;
	float padding[3];
};

struct alignas(16) Params
{
	std::array<Weight, 5> weight;
	Params(const std::array<float, 5>& weights = s_weight)
	{
		for (int i = 0; i < weight.size(); i++)
			weight[i].value = weights[i];
	}
};

BloomPass::BloomPass(
	const std::string& bloomDownSampleShaderPath,
	const std::string& bloomUpSampleShaderPath
)
{

	{
		ComputePipelineConfig config;
		ConfigureStorage(config);
		config.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
		config.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
		config.computePath = bloomDownSampleShaderPath;

		config
			.AddUnifromBuffer(0)
			.AddStorageImage(1)
			.AddUnifromTexture(2);

		if (config.Validate())
			_bloomDownSampleShader.Create(config);

		config.AddDefineMacro("FirstSampler");

		if (config.Validate())
			_bloomDownSampleShader_FirstSampler.Create(config);
	}

	{

		ComputePipelineConfig config;
		ConfigureStorage(config);
		config.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
		config.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
		config.computePath = bloomUpSampleShaderPath;

		config
			.AddUnifromBuffer(0)
			.AddStorageImage(1)
			.AddUnifromTexture(2);

		if (config.Validate())
			_bloomUpSampleShader.Create(config);
	}

}

void BloomPass::Draw(const std::vector<std::shared_ptr<Texture2D>>& bloomMipBuffers)
{
	if (bloomMipBuffers.size() < 2) return;

	auto cmd = VKCONTEXT->GetCommandBuffer();
	bloomMipBuffers.front()->Barrier(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);

	Params params;
	auto paramsUBO = std::make_shared<UniformBlock>(sizeof(params));
	paramsUBO->WriteDataAsync(cmd, &params, sizeof(params));
	paramsUBO->Barrier(cmd, BufferUsage::UniformRead);

	ComputeBindingRecord binding;
	binding.SetUniformBlock(paramsUBO, 0);

	for (uint32_t level = 1; level < bloomMipBuffers.size(); level++) {

		uint32_t prevLevel = level - 1;
		uint32_t curLevel = level;

		auto& prevImage = bloomMipBuffers[prevLevel];
		auto& curImage = bloomMipBuffers[curLevel];

		auto prevSize = prevImage->GetSize();
		auto curSize = curImage->GetSize();

		binding.SetStorageImage(curImage, vk::ImageAspectFlagBits::eColor, 1);
		binding.SetUniformTexture(prevImage, vk::ImageAspectFlagBits::eColor, 2);
		if (level == 1)
			_bloomDownSampleShader_FirstSampler.Bind(cmd, binding);
		else
			_bloomDownSampleShader.Bind(cmd, binding);
		cmd->dispatch((curSize.x + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X, (curSize.y + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y, 1);

		curImage->Barrier(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);
	}

	for (uint32_t level = bloomMipBuffers.size() - 1; level > 0; level--) {

		uint32_t prevLevel = level;
		uint32_t curLevel = level - 1;

		auto& prevImage = bloomMipBuffers[prevLevel];
		auto& curImage = bloomMipBuffers[curLevel];

		auto prevSize = prevImage->GetSize();
		auto curSize = curImage->GetSize();

		binding.SetStorageImage(curImage, vk::ImageAspectFlagBits::eColor, 1);
		binding.SetUniformTexture(prevImage, vk::ImageAspectFlagBits::eColor, 2);
		_bloomUpSampleShader.Bind(cmd, binding);
		cmd->dispatch((curSize.x + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X, (curSize.y + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y, 1);

		curImage->Barrier(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);
	}

	cmd->SubmitNowAndWait();
}
