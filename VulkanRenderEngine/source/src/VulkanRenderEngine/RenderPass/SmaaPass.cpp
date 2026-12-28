#include "vkstdafx.h"
#include "VulkanRenderEngine/RenderPass/SmaaPass.h"
#include "VulkanRenderEngine/RenderPass/SmaaTextures/AreaTex.h"
#include "VulkanRenderEngine/RenderPass/SmaaTextures/SearchTex.h"

namespace
{
	// 每个 pass 的 binding 0 都是输出 storage image，其余按传入的 binding 号依次声明为采样纹理。
	void CreateSmaaPipeline(ComputePipeline& shader, const std::string& computeShaderPath, const std::vector<uint32_t>& textureBindings)
	{
		ComputePipelineConfig config;
		config.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
		config.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
		config.computePath = computeShaderPath;

		config.AddStorageImage(0);
		for (uint32_t binding : textureBindings)
			config.AddUnifromTexture(binding);

		if (config.Validate())
			shader.Create(config);
	}

	// 边缘 / 权重 / LUT 全部是 8bit 非 sRGB 数据，双线性 + Clamp：伪 gather4 依赖硬件双线性插值
	TextureConfig MakeLinearClampConfig()
	{
		return TextureConfig{
			.minFilter = vk::Filter::eLinear,
			.magFilter = vk::Filter::eLinear,
			.wrapU = vk::SamplerAddressMode::eClampToEdge,
			.wrapV = vk::SamplerAddressMode::eClampToEdge,
			.anisotropy = false,
			.gammaCorrection = false
		};
	}
}

SmaaPass::SmaaPass(
	const std::string& edgeDetectionShaderPath,
	const std::string& blendingWeightShaderPath,
	const std::string& neighborhoodBlendingShaderPath
)
{
	// Pass 1：binding 0 = edgesTex（storage），binding 1 = colorTex
	CreateSmaaPipeline(_edgeDetectionShader, edgeDetectionShaderPath, { 1 });
	// Pass 2：binding 0 = blendTex（storage），1 = edgesTex，2 = areaTex，3 = searchTex
	CreateSmaaPipeline(_blendingWeightShader, blendingWeightShaderPath, { 1, 2, 3 });
	// Pass 3：binding 0 = outColor（storage），1 = blendTex，2 = colorTex
	CreateSmaaPipeline(_neighborhoodBlendingShader, neighborhoodBlendingShaderPath, { 1, 2 });
}

bool SmaaPass::IsValid() const
{
	return _edgeDetectionShader.IsValid()
		&& _blendingWeightShader.IsValid()
		&& _neighborhoodBlendingShader.IsValid();
}

void SmaaPass::EnsureTextures(uint32_t width, uint32_t height)
{
	const TextureConfig config = MakeLinearClampConfig();

	// 官方 LUT 字节数组直接按纹素紧密排布（AreaTex 每像素 2 字节、SearchTex 每像素 1 字节），
	// 传成普通纹理后用硬件双线性采样，和官方实现一致；不走 LoadFromFile（DDS 路径会强制转 RGBA8）
	if (!_areaTex || _areaTex->IsEmpty()
		|| _areaTex->GetWidth() != AREATEX_WIDTH || _areaTex->GetHeight() != AREATEX_HEIGHT)
	{
		_areaTex = std::make_shared<Texture2D>(AREATEX_WIDTH, AREATEX_HEIGHT, vk::Format::eR8G8Unorm, config);
		_areaTex->UpdateTextureData(const_cast<unsigned char*>(areaTexBytes));
	}

	if (!_searchTex || _searchTex->IsEmpty()
		|| _searchTex->GetWidth() != SEARCHTEX_WIDTH || _searchTex->GetHeight() != SEARCHTEX_HEIGHT)
	{
		_searchTex = std::make_shared<Texture2D>(SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, vk::Format::eR8Unorm, config);
		_searchTex->UpdateTextureData(const_cast<unsigned char*>(searchTexBytes));
	}

	const bool sizeMatches = _edgesTex && _blendTex
		&& !_edgesTex->IsEmpty() && !_blendTex->IsEmpty()
		&& _edgesTex->GetWidth() == width && _edgesTex->GetHeight() == height
		&& _blendTex->GetWidth() == width && _blendTex->GetHeight() == height;
	if (!sizeMatches)
	{
		_edgesTex = std::make_shared<Texture2D>(width, height, vk::Format::eR8G8B8A8Unorm, config);
		_blendTex = std::make_shared<Texture2D>(width, height, vk::Format::eR8G8B8A8Unorm, config);
	}
}

void SmaaPass::Draw(
	const std::shared_ptr<Texture2D>& outPut,
	const std::shared_ptr<Texture2D>& colorBuffer
)
{
	if (!outPut || outPut->IsEmpty() || !colorBuffer || colorBuffer->IsEmpty())
		return;
	if (!IsValid())
		return;
	if (outPut->GetWidth() != colorBuffer->GetWidth() || outPut->GetHeight() != colorBuffer->GetHeight())
		return;

	const uint32_t width = outPut->GetWidth();
	const uint32_t height = outPut->GetHeight();
	EnsureTextures(width, height);
	if (!_areaTex || _areaTex->IsEmpty() || !_searchTex || _searchTex->IsEmpty()
		|| !_edgesTex || _edgesTex->IsEmpty() || !_blendTex || _blendTex->IsEmpty())
		return;

	const uint32_t groupX = (width + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X;
	const uint32_t groupY = (height + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y;

	// 三个 pass 录进同一个命令缓冲；Bind 内部会按读写切换布局并插入 compute 屏障
	auto cmd = VKCONTEXT->GetCommandBuffer();

	// Pass 1：Luma 边缘检测 colorBuffer -> _edgesTex
	{
		ComputeBindingRecord binding;
		binding.SetStorageImage(_edgesTex, vk::ImageAspectFlagBits::eColor, 0);
		binding.SetUniformTexture(colorBuffer, vk::ImageAspectFlagBits::eColor, 1);
		_edgeDetectionShader.Bind(cmd, binding);
		cmd->dispatch(groupX, groupY, 1);
	}

	// Pass 2：混合权重计算 _edgesTex + LUT -> _blendTex
	{
		ComputeBindingRecord binding;
		binding.SetStorageImage(_blendTex, vk::ImageAspectFlagBits::eColor, 0);
		binding.SetUniformTexture(_edgesTex, vk::ImageAspectFlagBits::eColor, 1);
		binding.SetUniformTexture(_areaTex, vk::ImageAspectFlagBits::eColor, 2);
		binding.SetUniformTexture(_searchTex, vk::ImageAspectFlagBits::eColor, 3);
		_blendingWeightShader.Bind(cmd, binding);
		cmd->dispatch(groupX, groupY, 1);
	}

	// Pass 3：邻域混合 _blendTex + colorBuffer -> outPut
	{
		ComputeBindingRecord binding;
		binding.SetStorageImage(outPut, vk::ImageAspectFlagBits::eColor, 0);
		binding.SetUniformTexture(_blendTex, vk::ImageAspectFlagBits::eColor, 1);
		binding.SetUniformTexture(colorBuffer, vk::ImageAspectFlagBits::eColor, 2);
		_neighborhoodBlendingShader.Bind(cmd, binding);
		cmd->dispatch(groupX, groupY, 1);
	}

	cmd->SubmitNowAndWait();
}
