#pragma once

#include "EngineExport.h"
#include "VulkanRenderEngine/Base/ComputePipeline.h"
#include "VulkanRenderEngine/General/RenderState.h"

class HY_ENGINE_API AutoExposurePass
{
public:
	static constexpr uint32_t LocalExposureDownsample = 4;
	static constexpr uint32_t HistogramBinCount = 256;

	AutoExposurePass(
		const std::string& histogramPath,
		const std::string& localLuminancePath,
		const std::string& localBilateralPath);

	static std::shared_ptr<StorageBlock> CreateHistogramBuffer();
	static glm::u32vec2 GetLocalExposureSize(uint32_t width, uint32_t height);

	void Process(
		const std::shared_ptr<Texture2D>& hdrColor,
		const std::shared_ptr<StorageBlock>& histogramBuffer,
		const std::shared_ptr<Texture2D>& localLuminance,
		const std::shared_ptr<Texture2D>& localBilateralTemp,
		const std::shared_ptr<Texture2D>& localExposureMap,
		bool& localExposureMapIsNeutral,
		RenderState& state);

private:
	void UpdateGlobalExposure(
		const std::shared_ptr<Texture2D>& hdrColor,
		const std::shared_ptr<StorageBlock>& histogramBuffer,
		RenderState& state);
	void UpdateLocalExposure(
		const std::shared_ptr<Texture2D>& hdrColor,
		const std::shared_ptr<Texture2D>& localLuminance,
		const std::shared_ptr<Texture2D>& localBilateralTemp,
		const std::shared_ptr<Texture2D>& localExposureMap,
		RenderState& state);

	ComputePipeline _histogramShader;
	ComputePipeline _localLuminanceShader;
	ComputePipeline _localBilateralShader;
	int64_t _lastAdaptationTimestampUs = 0;
	float _adaptedEV100 = 0.0f;
	bool _adaptationInitialized = false;
};
