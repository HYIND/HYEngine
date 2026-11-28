#include "vkstdafx.h"
#include "VulkanRenderEngine/RenderPass/AutoExposurePass.h"
#include "VulkanRenderEngine/GlobalConfig.h"
#include "VulkanRenderEngine/Base/Texture2D.h"
#include <cstddef>

namespace
{
	struct HistogramSSBOParams
	{
		glm::ivec2 screenSize{};
		float histogramLogMin = -12.0f;
		float histogramLogMax = 16.0f;
		float centerWeight = 1.0f;
		uint32_t bins[AutoExposurePass::HistogramBinCount]{};
	};
	static_assert(offsetof(HistogramSSBOParams, bins) == sizeof(glm::ivec2) + sizeof(float) * 3);
	static_assert(sizeof(glm::ivec2) == 8);

	struct alignas(16) LocalBilateralParams
	{
		glm::ivec2 direction{};
		float globalLogLuminance = 0.0f;
		float strength = 0.0f;
		float maxStops = 0.0f;
		float spatialSigma = 1.0f;
		float rangeSigma = 1.0f;
		uint32_t applyCorrection = 0;
	};
	static_assert(sizeof(LocalBilateralParams) == 32);
}

AutoExposurePass::AutoExposurePass(
	const std::string& histogramPath,
	const std::string& localLuminancePath,
	const std::string& localBilateralPath)
{
	ComputePipelineConfig histogramConfig;
	histogramConfig.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
	histogramConfig.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
	histogramConfig.computePath = histogramPath;
	histogramConfig.AddStorageBuffer(0).AddStorageImage(1);
	if (histogramConfig.Validate())
		_histogramShader.Create(histogramConfig);

	ComputePipelineConfig localLuminanceConfig;
	localLuminanceConfig.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
	localLuminanceConfig.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
	localLuminanceConfig.AddDefineMacro("DOWNSAMPLE", LocalExposureDownsample);
	localLuminanceConfig.computePath = localLuminancePath;
	localLuminanceConfig.AddUnifromTexture(0).AddStorageImage(1);
	if (localLuminanceConfig.Validate())
		_localLuminanceShader.Create(localLuminanceConfig);

	ComputePipelineConfig localBilateralConfig;
	localBilateralConfig.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
	localBilateralConfig.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
	localBilateralConfig.computePath = localBilateralPath;
	localBilateralConfig
		.AddUnifromTexture(0) // source luminance / horizontal base
		.AddUnifromTexture(1) // original luminance guide
		.AddStorageImage(2);
	localBilateralConfig.AddPushConstant(sizeof(LocalBilateralParams));
	if (localBilateralConfig.Validate())
		_localBilateralShader.Create(localBilateralConfig);
}

std::shared_ptr<StorageBlock> AutoExposurePass::CreateHistogramBuffer()
{
	return std::make_shared<StorageBlock>(sizeof(HistogramSSBOParams));
}

glm::u32vec2 AutoExposurePass::GetLocalExposureSize(uint32_t width, uint32_t height)
{
	return {
		std::max(1u, (width + LocalExposureDownsample - 1) / LocalExposureDownsample),
		std::max(1u, (height + LocalExposureDownsample - 1) / LocalExposureDownsample)
	};
}

void AutoExposurePass::Process(
	const std::shared_ptr<Texture2D>& hdrColor,
	const std::shared_ptr<StorageBlock>& histogramBuffer,
	const std::shared_ptr<Texture2D>& localLuminance,
	const std::shared_ptr<Texture2D>& localBilateralTemp,
	const std::shared_ptr<Texture2D>& localExposureMap,
	bool& localExposureMapIsNeutral,
	RenderState& state)
{
	if (!hdrColor || hdrColor->IsEmpty() || !localExposureMap || localExposureMap->IsEmpty())
		return;

	if (state.option.flags.autoExposureOn && histogramBuffer && histogramBuffer->GetSize() >= sizeof(HistogramSSBOParams))
		UpdateGlobalExposure(hdrColor, histogramBuffer, state);
	else if (!state.option.flags.autoExposureOn)
	{
		_lastAdaptationTimestampUs = 0;
		_adaptationInitialized = false;
	}

	if (state.option.flags.localExposureOn
		&& localLuminance && !localLuminance->IsEmpty()
		&& localBilateralTemp && !localBilateralTemp->IsEmpty())
	{
		UpdateLocalExposure(hdrColor, localLuminance, localBilateralTemp, localExposureMap, state);
		localExposureMapIsNeutral = false;
		return;
	}
	if (localExposureMapIsNeutral)
		return;

	auto cmd = VKCONTEXT->GetCommandBuffer();
	localExposureMap->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);
	auto range = vk::ImageSubresourceRange()
		.setAspectMask(vk::ImageAspectFlagBits::eColor)
		.setBaseMipLevel(0).setLevelCount(1)
		.setBaseArrayLayer(0).setLayerCount(1);
	cmd->clearColorImage(localExposureMap->GetImage(), vk::ImageLayout::eGeneral, vk::ClearColorValue{ 0.0f, 0.0f, 0.0f, 0.0f }, range);
	localExposureMap->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);
	cmd->SubmitNow();
	localExposureMapIsNeutral = true;
}

void AutoExposurePass::UpdateGlobalExposure(
	const std::shared_ptr<Texture2D>& hdrColor,
	const std::shared_ptr<StorageBlock>& histogramBuffer,
	RenderState& state)
{
	const uint32_t width = hdrColor->GetWidth();
	const uint32_t height = hdrColor->GetHeight();
	HistogramSSBOParams params{};
	params.screenSize = glm::ivec2(width, height);
	const auto& options = state.option.postProcessParams;
	params.histogramLogMin = std::min(options.autoExposureHistogramLogMin, options.autoExposureHistogramLogMax);
	params.histogramLogMax = std::max(options.autoExposureHistogramLogMin, options.autoExposureHistogramLogMax);
	if (params.histogramLogMax - params.histogramLogMin < 0.01f)
		params.histogramLogMax = params.histogramLogMin + 0.01f;
	params.centerWeight = std::clamp(options.autoExposureCenterWeight, 0.0f, 1.0f);
	histogramBuffer->WriteData(&params, sizeof(params));

	auto cmd = VKCONTEXT->GetCommandBuffer();
	hdrColor->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);
	ComputeBindingRecord binding;
	binding.SetStorageBlock(histogramBuffer, 0);
	binding.SetStorageImage(hdrColor, vk::ImageAspectFlagBits::eColor, 1);
	_histogramShader.Bind(cmd, binding);
	cmd->dispatch(
		(width + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X,
		(height + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y,
		1);
	histogramBuffer->Barrier(cmd, BufferUsage::StorageWrite, BufferUsage::TransferRead);

	std::array<uint32_t, HistogramBinCount> bins{};
	if (!histogramBuffer->Readback(cmd, bins.data(), sizeof(bins), offsetof(HistogramSSBOParams, bins)))
		return;

	std::array<double, HistogramBinCount> logLuminanceByBin{};
	for (uint32_t i = 0; i < HistogramBinCount; ++i)
	{
		const double normalized = (double(i) + 0.5) / double(HistogramBinCount);
		logLuminanceByBin[i] = params.histogramLogMin
			+ normalized * (params.histogramLogMax - params.histogramLogMin);
	}

	uint64_t sampleCount = 0;
	for (uint32_t count : bins)
		sampleCount += count;

	double weightedLogLuminance = 0.0;
	double validWeight = 0.0;
	double lowPercent = std::clamp(double(options.autoExposureLowPercent), 0.0, 100.0);
	double highPercent = std::clamp(double(options.autoExposureHighPercent), 0.0, 100.0);
	if (lowPercent > highPercent)
		std::swap(lowPercent, highPercent);
	const double lowThreshold = double(sampleCount) * lowPercent * 0.01;
	const double highThreshold = double(sampleCount) * highPercent * 0.01;
	if (highPercent == lowPercent && sampleCount > 0)
	{
		uint64_t cumulative = 0;
		for (uint32_t i = 0; i < HistogramBinCount; ++i)
		{
			const uint64_t binEnd = cumulative + bins[i];
			if (bins[i] > 0 && (lowThreshold < double(binEnd) || binEnd == sampleCount))
			{
				weightedLogLuminance = logLuminanceByBin[i];
				validWeight = 1.0;
				break;
			}
			cumulative = binEnd;
		}
	}
	else
	{
		uint64_t cumulative = 0;
		for (uint32_t i = 0; i < HistogramBinCount; ++i)
		{
			const double binStart = double(cumulative);
			const double binEnd = binStart + double(bins[i]);
			const double keptStart = std::max(binStart, lowThreshold);
			const double keptEnd = std::min(binEnd, highThreshold);
			const double keptWeight = std::max(0.0, keptEnd - keptStart);
			weightedLogLuminance += logLuminanceByBin[i] * keptWeight;
			validWeight += keptWeight;
			cumulative += bins[i];
		}
	}

	const double averageLogLuminance = validWeight > 0.0 ? weightedLogLuminance / validWeight : std::log2(0.18);
	const float targetEV = float(std::log2(0.18) - averageLogLuminance)
		+ state.option.postProcessParams.exposureCompensationEV;
	const int64_t currentTimestampUs = state.renderRecord.frameStartMicroTimeStamp;
	const float previousEV = _adaptationInitialized
		? _adaptedEV100
		: state.option.postProcessParams.EV100;
	const float deltaSecond = _adaptationInitialized && currentTimestampUs >= _lastAdaptationTimestampUs
		? float(currentTimestampUs - _lastAdaptationTimestampUs) * 1e-6f
		: 0.0f;
	const float timeConstant = targetEV >= previousEV
		? state.option.postProcessParams.exposureIncreaseTimeConstant
		: state.option.postProcessParams.exposureDecreaseTimeConstant;
	float currentEV = previousEV;
	if (!_adaptationInitialized)
		currentEV = previousEV;
	else if (timeConstant > 0.0f)
	{
		const float alpha = 1.0f - std::exp(-deltaSecond / timeConstant);
		currentEV = previousEV + (targetEV - previousEV) * alpha;
	}
	else
		currentEV = targetEV;
	const float minExposureEV = std::min(options.autoExposureMinEV, options.autoExposureMaxEV);
	const float maxExposureEV = std::max(options.autoExposureMinEV, options.autoExposureMaxEV);
	_adaptedEV100 = std::clamp(currentEV, minExposureEV, maxExposureEV);
	_lastAdaptationTimestampUs = currentTimestampUs;
	_adaptationInitialized = true;
	state.option.postProcessParams.EV100 = _adaptedEV100;
}

void AutoExposurePass::UpdateLocalExposure(
	const std::shared_ptr<Texture2D>& hdrColor,
	const std::shared_ptr<Texture2D>& localLuminance,
	const std::shared_ptr<Texture2D>& localBilateralTemp,
	const std::shared_ptr<Texture2D>& localExposureMap,
	RenderState& state)
{
	const uint32_t localWidth = localLuminance->GetWidth();
	const uint32_t localHeight = localLuminance->GetHeight();
	auto cmd = VKCONTEXT->GetCommandBuffer();
	hdrColor->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);
	localLuminance->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);
	ComputeBindingRecord luminanceBinding;
	luminanceBinding.SetUniformTexture(hdrColor, vk::ImageAspectFlagBits::eColor, 0);
	luminanceBinding.SetStorageImage(localLuminance, vk::ImageAspectFlagBits::eColor, 1);
	_localLuminanceShader.Bind(cmd, luminanceBinding);
	cmd->dispatch(
		(localWidth + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X,
		(localHeight + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y,
		1);
	localLuminance->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);

	const auto& option = state.option.postProcessParams;
	LocalBilateralParams params{};
	params.globalLogLuminance = std::log2(0.18f) - option.EV100;
	params.strength = std::clamp(option.localExposureStrength, 0.0f, 1.0f);
	params.maxStops = std::max(option.localExposureMaxStops, 0.0f);
	params.spatialSigma = std::max(option.localExposureSpatialSigma, 0.01f);
	params.rangeSigma = std::max(option.localExposureRangeSigma, 0.01f);

	localBilateralTemp->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);
	ComputeBindingRecord horizontalBinding;
	horizontalBinding.SetUniformTexture(localLuminance, vk::ImageAspectFlagBits::eColor, 0);
	horizontalBinding.SetUniformTexture(localLuminance, vk::ImageAspectFlagBits::eColor, 1);
	horizontalBinding.SetStorageImage(localBilateralTemp, vk::ImageAspectFlagBits::eColor, 2);
	params.direction = glm::ivec2(1, 0);
	params.applyCorrection = 0;
	_localBilateralShader.SetPushConstants(cmd, &params, sizeof(params));
	_localBilateralShader.Bind(cmd, horizontalBinding);
	cmd->dispatch(
		(localWidth + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X,
		(localHeight + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y,
		1);
	localBilateralTemp->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);

	localLuminance->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);
	localExposureMap->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);
	ComputeBindingRecord verticalBinding;
	verticalBinding.SetUniformTexture(localBilateralTemp, vk::ImageAspectFlagBits::eColor, 0);
	verticalBinding.SetUniformTexture(localLuminance, vk::ImageAspectFlagBits::eColor, 1);
	verticalBinding.SetStorageImage(localExposureMap, vk::ImageAspectFlagBits::eColor, 2);
	params.direction = glm::ivec2(0, 1);
	params.applyCorrection = 1;
	_localBilateralShader.SetPushConstants(cmd, &params, sizeof(params));
	_localBilateralShader.Bind(cmd, verticalBinding);
	cmd->dispatch(
		(localWidth + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X,
		(localHeight + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y,
		1);
	localExposureMap->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);
	cmd->SubmitNow();
}
