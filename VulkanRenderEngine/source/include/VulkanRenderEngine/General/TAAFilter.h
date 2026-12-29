#pragma once

#include "EngineExport.h"
#include "VulkanRenderEngine/Base/ComputePipeline.h"

class HY_ENGINE_API TAAFilter
{
public:
	struct alignas(16) Params
	{
		float historyWeight = 0.92;
		float motionWeightScale = 0.25;
		// 深度消隐：参与历史双线性采样的每个纹素各自用上一帧深度校验（局部静止时允许跨轮廓以保留 AA）
		float depthRelTolerance = 0.05;   // 期望视深的相对容差，超出后在此宽度内把该历史纹素权重软降到 0
		float depthSlopeTolerance = 0.5;  // 按当前像素局部视深梯度放宽的容差系数，吸收斜面与亚像素错位
		float clipDecayStrength = 4.0;    // 颜色裁剪 anti-lag 强度：1 / (1 + strength * clipError)
	};

	TAAFilter(const std::string& shaderPath = "shader/Temporal/TAAFilter.comp");

	static glm::vec2 GetJitterPixels(uint32_t frameIndex);

	void Execute(
		const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
		const std::shared_ptr<Texture2D>& currentColor,
		const std::shared_ptr<Texture2D>& historyColor,
		const std::shared_ptr<Texture2D>& currentPosition,
		const std::shared_ptr<Texture2D>& currentDepth,
		const std::shared_ptr<Texture2D>& motionVector,
		const std::shared_ptr<Texture2D>& previousDepth,
		const std::shared_ptr<Texture2D>& outputColor,
		const Params& params,
		std::shared_ptr<UniformBlock>& currentCameraUBO,
		std::shared_ptr<UniformBlock>& previousCameraUBO
	);

private:
	ComputePipeline _pipeline;
};
