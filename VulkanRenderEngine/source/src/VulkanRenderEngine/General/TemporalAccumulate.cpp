#include "vkstdafx.h"
#include "VulkanRenderEngine/General/TemporalAccumulate.h"
#include <cstddef>

namespace
{
	// std140 scalar offsets in TemporalAccumulate.comp. Size alone misses a skipped scalar.
	using TemporalParams = TemporalAccumulate::Params;
	static_assert(sizeof(TemporalParams) == 96 && alignof(TemporalParams) == 16);
	static_assert(offsetof(TemporalParams, antilagStrength) == 64);
	static_assert(offsetof(TemporalParams, entityIdValid) == 68);
	static_assert(offsetof(TemporalParams, hitEntityIdValid) == 72);
	static_assert(offsetof(TemporalParams, entityMismatchWeight) == 76);
	static_assert(offsetof(TemporalParams, hitDistanceSentinel) == 80);
	static_assert(offsetof(TemporalParams, positionMismatchWeight) == 84);

	// 与 Temporal/TemporalHistoryClamp.comp 的 push constant 对应
	struct HistoryClampPushConstant
	{
		float clampGamma;
		float antilagStrength;
		float fastFrames;
		uint32_t debugMode;
		float maxLength;
	};
}

TemporalAccumulate::TemporalAccumulate(const std::string& temporalAccumulateShaderPath, const std::string& historyClampShaderPath)
{
	{
		ComputePipelineConfig clampConfig;
		clampConfig.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
		clampConfig.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
		clampConfig.computePath = historyClampShaderPath;
		clampConfig
			.AddStorageImage(1)			// 累积结果（读写）
			.AddStorageImage(2)			// 矩（读写）
			.AddUnifromTexture(3)		// 本帧快速历史
			.AddUnifromTexture(4)		// 深度
			.AddStorageImage(5)			// 调试热力图（裁剪量）
			.AddPushConstant(sizeof(HistoryClampPushConstant));
		if (clampConfig.Validate())
			_clampPipeline.Create(clampConfig);
	}

	ComputePipelineConfig config;
	config.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
	config.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
	config.computePath = temporalAccumulateShaderPath;

	config
		.AddCameraUnifromDataBinding()
		.AddUnifromBuffer(0)
		.AddStorageImage(1)
		.AddStorageImage(2)
		.AddUnifromTexture(3)
		.AddUnifromTexture(4)
		.AddUnifromTexture(5)
		.AddUnifromTexture(6)
		.AddUnifromTexture(7)
		.AddUnifromTexture(8)
		.AddUnifromTexture(9)
		.AddUnifromTexture(10)
		.AddUnifromTexture(11)
		.AddUnifromTexture(12)
		.AddStorageImage(13)		// 调试热力图
		.AddUnifromTexture(14)		// metallic / roughness（镜面信号的虚像重投影按粗糙度分配）
		.AddUnifromTexture(15)		// 快速历史（上一帧）
		.AddStorageImage(16)		// 快速历史（这一帧）
		.AddUnifromTexture(17)		// 命中点运动（镜面信号，可选）
		// 以下四项为可选的物体 ID 绑定：不给时绑定 1×1 占位贴图，shader 靠 entityIdValid/hitEntityIdValid 决定读不读
		.AddUnifromTexture(18)		// 当前帧表面 entityId
		.AddUnifromTexture(19)		// 上一帧表面 entityId
		.AddUnifromTexture(20)		// 本帧命中物体 entityId（镜面信号）
		.AddUnifromTexture(21);	// 上一帧命中物体 entityId（镜面信号）

	if (config.Validate())
		_pipeline.Create(config);

}

void TemporalAccumulate::Execute(
	const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
	const std::shared_ptr<Texture2D>& originImage,
	const std::shared_ptr<Texture2D>& positionMap,
	const std::shared_ptr<Texture2D>& normalMap,
	const std::shared_ptr<Texture2D>& depthMap,
	const std::shared_ptr<Texture2D>& motionVectorMap,
	const std::shared_ptr<Texture2D>& prevPositionMap,
	const std::shared_ptr<Texture2D>& prevDepthMap,
	const std::shared_ptr<Texture2D>& outputColorImage,
	const std::shared_ptr<Texture2D>& outputMomentImage,
	const std::shared_ptr<Texture2D>& historyColorImage,
	const std::shared_ptr<Texture2D>& historyMomentImage,
	const Params& params,
	std::shared_ptr<UniformBlock>& curCameraUBO,
	std::shared_ptr<UniformBlock>& prevCameraUBO,
	const std::shared_ptr<Texture2D>& metallicRoughnessMap,
	const std::shared_ptr<Texture2D>& hitMotionMap,
	const std::shared_ptr<Texture2D>& currentEntityIdMap,
	const std::shared_ptr<Texture2D>& prevEntityIdMap,
	const std::shared_ptr<Texture2D>& hitEntityIdMap,
	const std::shared_ptr<Texture2D>& prevHitEntityIdMap
)
{
	auto size = outputColorImage->GetSize();

	// 快速历史：尺寸变了（或第一次）就重建，这一帧不读旧内容
	for (auto& tex : _fastHistory)
	{
		if (!tex || tex->IsEmpty() || tex->GetWidth() != size.x || tex->GetHeight() != size.y)
		{
			tex = std::make_shared<Texture2D>(size.x, size.y, vk::Format::eR16G16B16A16Sfloat);
			_fastValid = false;
		}
	}
	const auto& fastRead = _fastHistory[_fastWriteIndex ^ 1u];
	const auto& fastWrite = _fastHistory[_fastWriteIndex];
	fastRead->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);
	fastRead->Barrier(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);
	fastWrite->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);

	Params shaderParams = params;
	shaderParams.fastHistoryValid = _fastValid ? 1u : 0u;
	const bool hasHitMotion = hitMotionMap && !hitMotionMap->IsEmpty() && params.signalType == static_cast<uint32_t>(SignalType::Specular);
	shaderParams.hitMotionValid = hasHitMotion ? 1u : 0u;

	// 物体 ID：通用模块不强制要求，只有当前/历史（或命中/历史命中）两张都给了才算有效
	const bool hasEntityId = currentEntityIdMap && !currentEntityIdMap->IsEmpty() && prevEntityIdMap && !prevEntityIdMap->IsEmpty();
	shaderParams.entityIdValid = hasEntityId ? 1u : 0u;
	// 注意：不依赖 hasHitMotion——软件光追没有命中点运动（hitMotionMap 为空）但一样有命中物体 ID，
	// 虚像重投影本身只要求是镜面信号，不要求有运动数据（hitMotionValid 只影响虚像位置里"命中点自身在动"那一项修正）
	const bool hasHitEntityId = params.signalType == static_cast<uint32_t>(SignalType::Specular)
		&& hitEntityIdMap && !hitEntityIdMap->IsEmpty() && prevHitEntityIdMap && !prevHitEntityIdMap->IsEmpty();
	shaderParams.hitEntityIdValid = hasHitEntityId ? 1u : 0u;

	auto paramsUBO = std::make_shared<UniformBlock>(sizeof(shaderParams));
	paramsUBO->WriteDataAsync(cmd, &shaderParams, sizeof(shaderParams));
	paramsUBO->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::UniformRead);

	outputColorImage->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);

	vk::ClearColorValue clearColor = { 0.0f, 0.0f, 0.0f, 1.0f };
	vk::ClearColorValue clearMoments = { 0.0f, 0.0f, 0.0f, 0.0f };
	vk::ImageSubresourceRange range;
	range.setAspectMask(vk::ImageAspectFlagBits::eColor)
		.setBaseArrayLayer(0)
		.setLayerCount(1)
		.setBaseMipLevel(0)
		.setLevelCount(1);
	cmd->clearColorImage(outputColorImage->GetImage(), vk::ImageLayout::eGeneral, clearColor, range);
	cmd->clearColorImage(outputMomentImage->GetImage(), vk::ImageLayout::eGeneral, clearMoments, range);

	// 调试输出：开调试时写 _debugTexture，否则绑 1×1 占位（shader 在 debugMode 为 0 时不写它）
	std::shared_ptr<Texture2D> debugTarget;
	if (params.debugMode != 0)
	{
		if (!_debugTexture || _debugTexture->IsEmpty() || _debugTexture->GetWidth() != size.x || _debugTexture->GetHeight() != size.y)
			_debugTexture = std::make_shared<Texture2D>(size.x, size.y, vk::Format::eR16G16B16A16Sfloat);
		debugTarget = _debugTexture;
	}
	else
	{
		if (!_dummyDebugTexture)
			_dummyDebugTexture = std::make_shared<Texture2D>(1, 1, vk::Format::eR16G16B16A16Sfloat);
		debugTarget = _dummyDebugTexture;
	}
	_debugWritten = params.debugMode != 0;
	debugTarget->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);

	// 物体 ID 占位：没给对应纹理时绑它（R32_UINT，和 gEntityId 同格式，shader 不会读到它，因为 valid 标志为 0）
	if (!hasEntityId || !hasHitEntityId)
	{
		if (!_dummyEntityIdTexture)
			_dummyEntityIdTexture = std::make_shared<Texture2D>(1, 1, vk::Format::eR32Uint);
	}
	const auto& entityIdCur = hasEntityId ? currentEntityIdMap : _dummyEntityIdTexture;
	const auto& entityIdPrev = hasEntityId ? prevEntityIdMap : _dummyEntityIdTexture;
	const auto& hitEntityIdCur = hasHitEntityId ? hitEntityIdMap : _dummyEntityIdTexture;
	const auto& hitEntityIdPrev = hasHitEntityId ? prevHitEntityIdMap : _dummyEntityIdTexture;

	ComputeBindingRecord binding;
	binding.SetCameraUnifromData(curCameraUBO, prevCameraUBO);
	binding.SetUniformBlock(paramsUBO, 0);
	binding.SetStorageImage(outputColorImage, vk::ImageAspectFlagBits::eColor, 1);
	binding.SetStorageImage(outputMomentImage, vk::ImageAspectFlagBits::eColor, 2);
	binding.SetUniformTexture(originImage, vk::ImageAspectFlagBits::eColor, 3);
	binding.SetUniformTexture(historyColorImage, vk::ImageAspectFlagBits::eColor, 4);
	binding.SetUniformTexture(historyMomentImage, vk::ImageAspectFlagBits::eColor, 5);
	binding.SetUniformTexture(positionMap, vk::ImageAspectFlagBits::eColor, 6);
	binding.SetUniformTexture(normalMap, vk::ImageAspectFlagBits::eColor, 7);
	binding.SetUniformTexture(depthMap, vk::ImageAspectFlagBits::eDepth, 8);
	binding.SetUniformTexture(motionVectorMap, vk::ImageAspectFlagBits::eColor, 9);
	binding.SetUniformTexture(prevPositionMap, vk::ImageAspectFlagBits::eColor, 10);
	// Binding 11 is reserved. Reuse the existing dummy source instead of keeping a history image.
	binding.SetUniformTexture(normalMap, vk::ImageAspectFlagBits::eColor, 11);
	binding.SetUniformTexture(prevDepthMap, vk::ImageAspectFlagBits::eDepth, 12);
	binding.SetStorageImage(debugTarget, vk::ImageAspectFlagBits::eColor, 13);
	// 非镜面信号不读 binding 14，没给就拿法线图占位
	binding.SetUniformTexture(metallicRoughnessMap ? metallicRoughnessMap : normalMap, vk::ImageAspectFlagBits::eColor, 14);
	binding.SetUniformTexture(fastRead, vk::ImageAspectFlagBits::eColor, 15);
	binding.SetStorageImage(fastWrite, vk::ImageAspectFlagBits::eColor, 16);
	// 没有命中点运动时拿法线图占位（shader 在 hitMotionValid 为 0 时不读）
	binding.SetUniformTexture(hasHitMotion ? hitMotionMap : normalMap, vk::ImageAspectFlagBits::eColor, 17);
	binding.SetUniformTexture(entityIdCur, vk::ImageAspectFlagBits::eColor, 18);
	binding.SetUniformTexture(entityIdPrev, vk::ImageAspectFlagBits::eColor, 19);
	binding.SetUniformTexture(hitEntityIdCur, vk::ImageAspectFlagBits::eColor, 20);
	binding.SetUniformTexture(hitEntityIdPrev, vk::ImageAspectFlagBits::eColor, 21);

	_pipeline.Bind(cmd, binding);
	cmd->dispatch((size.x + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X, (size.y + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y, 1);

	// ---------------- 历史裁剪：用本帧快速历史的 3×3 邻域裁累积结果（要等上面写完，单独一次 dispatch） ----------------
	outputColorImage->Barrier(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);
	outputMomentImage->Barrier(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);
	fastWrite->Barrier(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);
	{
		ComputeBindingRecord clampBinding;
		clampBinding.SetStorageImage(outputColorImage, vk::ImageAspectFlagBits::eColor, 1);
		clampBinding.SetStorageImage(outputMomentImage, vk::ImageAspectFlagBits::eColor, 2);
		clampBinding.SetUniformTexture(fastWrite, vk::ImageAspectFlagBits::eColor, 3);
		clampBinding.SetUniformTexture(depthMap, vk::ImageAspectFlagBits::eDepth, 4);
		clampBinding.SetStorageImage(debugTarget, vk::ImageAspectFlagBits::eColor, 5);

		HistoryClampPushConstant pc{
			.clampGamma = params.varianceClipGamma,
			.antilagStrength = std::max(0.0f, params.antilagStrength),
			.fastFrames = std::max(1.0f, params.fastHistoryLength),
			.debugMode = params.debugMode,
			.maxLength = float(std::max(params.maxAccumulateCount, 1u))
		};
		_clampPipeline.SetPushConstants(cmd, &pc, sizeof(pc));
		_clampPipeline.Bind(cmd, clampBinding);
		cmd->dispatch((size.x + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X, (size.y + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y, 1);
	}
	// 累积结果之后会被拷进历史、再被空域滤波读：交给调用方的绑定 / 拷贝去转换布局，这里只保证写完
	outputColorImage->Barrier(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);
	outputMomentImage->Barrier(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);

	// 这一帧写的那张下一帧读
	_fastWriteIndex ^= 1u;
	_fastValid = true;

}

std::shared_ptr<Texture2D> TemporalAccumulate::GetDebugTexture() const
{
	return _debugWritten ? _debugTexture : nullptr;
}
