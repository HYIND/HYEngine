#include "vkstdafx.h"
#include "VulkanRenderEngine/General/RenderHelper.h"
#include "VulkanRenderEngine/General/AreaLightTextureManager.h"
#include "VulkanRenderEngine/RenderPass/RayTraceReflectPass.h"
#include "VulkanRenderEngine/General/IndirectDrawManager.h"
#include "VulkanRenderEngine/General/IndirectLightingPolicy.h"
#include "VulkanRenderEngine/RenderPass/VolumeCalculatePass.h"


struct CubeParams {
	uint32_t CubeEnable = 0;
	uint32_t IBLEnable = 0;
};

struct RayTraceParams
{
	float tMin = 0.f;
	float tMax = 0.f;
	uint32_t maxBounce = 0;
	uint32_t sampleRayCount = 0;
	uint32_t frameIndex;
};


RayTraceReflectPass::RayTraceReflectPass(const std::string& rayTraceComputerShaderPath)
	:
	_firstDrawTemporal(true),
	_enable(false)
{

	{
		ComputePipelineConfig config;
		config.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
		config.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
		config.AddDefineMacro("Max_Recursive_Depth", GlobalConfig::RayTrace_Max_Recursive_Depth);
		config.AddDefineMacro("Max_Bounce_limit", GlobalConfig::RayTrace_Max_Bounce_limit);
		config.computePath = rayTraceComputerShaderPath;

		config
			.AddCameraUnifromDataBinding()
			.AddBindlessMaterialTextureBinding()
			.AddLightDataBinding()
			.AddStorageBuffer(0)
			.AddStorageBuffer(1)
			.AddStorageBuffer(2)
			.AddStorageBuffer(3)
			.AddStorageBuffer(4)
			.AddUnifromBuffer(5)
			.AddUnifromBuffer(6)
			.AddStorageImage(7)
			.AddUnifromTexture(8)
			.AddUnifromTexture(9)
			.AddUnifromTexture(10)
			.AddUnifromTexture(11)
			.AddUnifromTexture(12)
			.AddUnifromTexture(13)
			.AddUnifromTexture(14)
			.AddUnifromTexture(15)
			.AddUnifromTexture(16)
			.AddUnifromTexture(17)
			.AddUnifromTexture(18)
			.AddUnifromBuffer(19)		// 反射光线上的高度雾（ReflectionFog.comp，和主画面同一份参数）
			.AddStorageImage(24)		// 第一次反弹命中点运动
			.AddStorageImage(25)		// 第一次反弹命中物体 ID（可选，供 TemporalAccumulate 做虚像历史判定）
			.AddUnifromTexture(GeneralBindingPoint::STBNVec2);

		if (config.Validate())
			_rayTraceShader.Create(config);
	}

	_RayTraceParamsUBO = std::make_shared<UniformBlock>(sizeof(RayTraceParams));
}

RayTraceReflectPass::~RayTraceReflectPass()
{}

bool RayTraceReflectPass::ShouldExecute(RenderGraph::FrameDataRegistry& registry, RenderState& state)
{
	if (!_enable || state.option.rayTraceReflectParams.maxBounceLimit < 0)
		return false;
	return true;
}

void RayTraceReflectPass::Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state)
{
	if (!ShouldExecute(registry, state))
		return;

	FrameRenderData data;

	data.gPosition = ctx.GetInput(0);
	data.gNormal = ctx.GetInput(1);
	data.gAlbedoOpacity = ctx.GetInput(2);
	data.gMetallicRoughness = ctx.GetInput(3);
	data.atlasShadowMap = ctx.GetInput(4);
	data.ssaoMap = ctx.GetInput(5);
	data.gMotionVector = ctx.GetInput(6);

	data.gDepthStencil = ctx.GetFrameLocal(0);

	data.originTexture = ctx.GetTemp(0);
	data.temporalAccumulateColorTexture = ctx.GetTemp(1);
	data.temporalAccumulateMomentTexture = ctx.GetTemp(2);
	data.spatialDenoisingTempTexture = ctx.GetTemp(3);
	data.denoisedTexture = ctx.GetTemp(4);
	data.hitMotionTexture = ctx.GetTemp(5);

	data.temporalAccumulateHistoryColorTexture = ctx.GetPersitent(0);
	data.temporalAccumulateHistoryMomentTexture = ctx.GetPersitent(1);
	data.gPrevPosition = ctx.GetPersitent(2);
	data.gPrevDepthStencil = ctx.GetPersitent(3);

	data.outPutTexture = ctx.GetOutput(0);

	auto cmd = cmdCtx.GetCmd();

	if (!DrawRayTraceReflect(cmd, data, registry, state)) return;

	if (!DrawTemporalAccumulate(cmd, data, state)) return;

	if (data.temporalAccumulateColorTexture && data.temporalAccumulateHistoryColorTexture)
		Texture2D::CopyTextureAsync(cmd, data.temporalAccumulateColorTexture, data.temporalAccumulateHistoryColorTexture);
	if (data.temporalAccumulateMomentTexture && data.temporalAccumulateHistoryMomentTexture)
		Texture2D::CopyTextureAsync(cmd, data.temporalAccumulateMomentTexture, data.temporalAccumulateHistoryMomentTexture);
	if (cmd->IsRecording())
		cmd->SubmitToQueue();

	if (!DrawSpatialDenoising(cmd, data, state)) return;

	if (!DrawUpsample(cmd, data, state)) return;

	//if (!DrawScale(data, state)) return;
}

void RayTraceReflectPass::FrameBegin(RenderGraph::FrameDataRegistry& registry, RenderState& state)
{
	SetEnable(GetIndirectLightingPolicy(state).RunsRTR());

	if (!ShouldExecute(registry, state))
		return;

	auto& binding = registry.Get<ComputeBindingRecord>("binding");

	{
		//光追参数
		RayTraceParams params{
			.tMin = std::max(0.f, state.option.rayTraceReflectParams.tMin),
			.tMax = std::max(0.f, state.option.rayTraceReflectParams.tMax),
			.maxBounce = std::max((uint32_t)1, std::min(state.option.rayTraceReflectParams.maxBounceLimit, GlobalConfig::RayTrace_Max_Bounce_limit)),
			.sampleRayCount = std::max((uint32_t)1, state.option.rayTraceReflectParams.NumSamples),
			.frameIndex = static_cast<uint32_t>(state.renderRecord.frameIndex)
		};
		_RayTraceParamsUBO->WriteData(&params, sizeof(RayTraceParams));
		binding.SetUniformBlock(_RayTraceParamsUBO, 5);
		binding.SetUniformTexture2DArray(RenderHelper::GetSTBNVec2(), vk::ImageAspectFlagBits::eColor, GeneralBindingPoint::STBNVec2);
	}
}

void RayTraceReflectPass::SetGeneralBuffer(std::shared_ptr<RayTraceGeneralBuffer> buffer) {
	_buffers = buffer;
}

bool RayTraceReflectPass::DrawRayTraceReflect(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, FrameRenderData& data, RenderGraph::FrameDataRegistry& registry, RenderState& state)
{
	auto& target = data.originTexture;

	if (!target || target->IsEmpty())
		return false;
	if (!data.hitMotionTexture || data.hitMotionTexture->IsEmpty())
		return false;

	auto size = target->GetSize();
	target->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);

	vk::ClearColorValue clearColor = { 0.0f, 0.0f, 0.0f, 0.0f };
	vk::ImageSubresourceRange range;
	range.setAspectMask(vk::ImageAspectFlagBits::eColor)
		.setBaseArrayLayer(0)
		.setLayerCount(1)
		.setBaseMipLevel(0)
		.setLevelCount(1);
	cmd->clearColorImage(target->GetImage(), vk::ImageLayout::eGeneral, clearColor, range);
	target->Barrier(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);
	data.hitMotionTexture->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);
	cmd->clearColorImage(data.hitMotionTexture->GetImage(), vk::ImageLayout::eGeneral, clearColor, range);
	data.hitMotionTexture->Barrier(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);

	auto& binding = registry.Get<ComputeBindingRecord>("binding");

	CubeParams cubeParams;
	const IBLResources ibl = SelectIBLResources(state);

	// cubeMap（天空反射）优先用 IBL 产出的最终天空 cube（含云），和 IBL 一致；
	// 没有 IBL 时回退到原始大气 / 天空盒 cube，保证关闭云与旧行为一致。
	std::shared_ptr<TextureCube> cubeMap;
	if (ibl.skyCube && !ibl.skyCube->IsEmpty())
	{
		cubeParams.CubeEnable = true;
		cubeMap = ibl.skyCube;
	}
	else if (state.skyAtmosphereParams.hasSkyAtmospherePreData)
	{
		if (state.skyAtmosphereParams.skyCube && !state.skyAtmosphereParams.skyCube->IsEmpty())
		{
			cubeParams.CubeEnable = true;
			cubeMap = state.skyAtmosphereParams.skyCube;
		}
	}
	else if (state.option.flags.skyboxOn)
	{
		if (state.skyboxParams.skyCube && !state.skyboxParams.skyCube->IsEmpty())
		{
			cubeParams.CubeEnable = true;
			cubeMap = state.skyboxParams.skyCube;
		}
	}

	std::shared_ptr<TextureCube> IBLDiffuse;
	std::shared_ptr<TextureCube> IBLPrefilter;
	std::shared_ptr<Texture2D> IBLBrdfLUT;
	if (ibl.IBLReady())
	{
		cubeParams.IBLEnable = true;
		IBLDiffuse = ibl.diffuse;
		IBLPrefilter = ibl.prefilter;
		IBLBrdfLUT = ibl.brdfLUT;
	}

	auto paramsUBO = std::make_shared<UniformBlock>(sizeof(cubeParams));
	paramsUBO->WriteDataAsync(cmd, &cubeParams, sizeof(cubeParams));
	paramsUBO->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::UniformRead);

	if (!BindGeneralData(binding))
		return false;

	binding.SetLightStorageData(
		state.lights.ssbo_dirLightMeta,
		state.lights.ssbo_dirLightCascade,
		state.lights.ssbo_pointLightMeta,
		state.lights.ssbo_spotLightMeta,
		state.lights.ssbo_dirLightCascadeDistances,
		state.lights.ssbo_areaLightMeta,
		RenderHelper::GetLTCMat(),
		RenderHelper::GetLTCAmp(),
		AreaLightTextureManager::Instance(),
		state.lights.areaShadowEvsmAtlas
	);


	binding.SetCameraUnifromData(state.camera.curUBO, state.camera.prevUBO);
	binding.SetBindlessMaterialTexture(IndirectDrawManager::Instance()->GetMaterialSSBO(), BindlessTextureManager::Instance());
	binding.SetUniformBlock(paramsUBO, 6);
	binding.SetUniformBlock(CreateReflectionFogUniformBlock(cmd, state, state.option.rayTraceReflectParams.fogVolumeMode), 19);
	binding.SetStorageImage(target, vk::ImageAspectFlagBits::eColor, 7);
	binding.SetStorageImage(data.hitMotionTexture, vk::ImageAspectFlagBits::eColor, 24);
	binding.SetUniformTexture(data.gPosition, vk::ImageAspectFlagBits::eColor, 8);
	binding.SetUniformTexture(data.gNormal, vk::ImageAspectFlagBits::eColor, 9);
	binding.SetUniformTexture(data.gAlbedoOpacity, vk::ImageAspectFlagBits::eColor, 10);
	binding.SetUniformTexture(data.gMetallicRoughness, vk::ImageAspectFlagBits::eColor, 11);
	binding.SetUniformTexture(data.gDepthStencil, vk::ImageAspectFlagBits::eDepth, 12);
	binding.SetUniformTexture(data.atlasShadowMap, vk::ImageAspectFlagBits::eDepth, 13);
	binding.SetUniformTexture(data.ssaoMap, vk::ImageAspectFlagBits::eColor, 14);

	if (cubeParams.CubeEnable)
		binding.SetUniformTextureCube(cubeMap, vk::ImageAspectFlagBits::eColor, 15);

	if (cubeParams.IBLEnable)
	{
		binding.SetUniformTextureCube(IBLDiffuse, vk::ImageAspectFlagBits::eColor, 16);
		binding.SetUniformTextureCube(IBLPrefilter, vk::ImageAspectFlagBits::eColor, 17);
		binding.SetUniformTexture(IBLBrdfLUT, vk::ImageAspectFlagBits::eColor, 18);
	}

	_rayTraceShader.Bind(cmd, binding);
	cmd->dispatch((size.x + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X, (size.y + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y, 1);

	cmd->SubmitToQueue();

	return true;
}

bool RayTraceReflectPass::DrawTemporalAccumulate(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, FrameRenderData& data, RenderState& state)
{
	auto& source = data.originTexture;
	auto& target = data.temporalAccumulateColorTexture;
	auto& moment = data.temporalAccumulateMomentTexture;

	if (!source
		|| source->IsEmpty()
		|| !target
		|| target->IsEmpty()
		|| !moment
		|| moment->IsEmpty()
		)
		return false;

	if (_firstDrawTemporal)
	{
		vk::ClearColorValue clearColor = { 0.0f, 0.0f, 0.0f, 1.0f };
		vk::ClearColorValue clearMoments = { 0.0f, 0.0f, 0.0f, 0.0f };
		vk::ImageSubresourceRange range;
		range.setAspectMask(vk::ImageAspectFlagBits::eColor)
			.setBaseArrayLayer(0)
			.setLayerCount(1)
			.setBaseMipLevel(0)
			.setLevelCount(1);
		cmd->clearColorImage(data.temporalAccumulateHistoryColorTexture->GetImage(), vk::ImageLayout::eGeneral, clearColor, range);
		cmd->clearColorImage(data.temporalAccumulateHistoryMomentTexture->GetImage(), vk::ImageLayout::eGeneral, clearMoments, range);
		_firstDrawTemporal = false;
	}

	TemporalAccumulate::Params params{
		.maxAccumulateCount = state.option.rayTraceReflectParams.maxAccumulateCount,
		.depthThreshold = state.option.rayTraceReflectParams.depthThreshold,
		.positiondistThreshold = state.option.rayTraceReflectParams.positiondistThreshold,
		.normalThreshold = state.option.rayTraceReflectParams.normalThreshold,
		.motionWeightScale = state.option.rayTraceReflectParams.motionWeightScale,
		.varianceClipGamma = state.option.rayTraceReflectParams.varianceClipGamma,
		.debugMode = state.option.denoiseDebug.ModeFor(Scene3DRenderOption::DenoiseDebugTarget::RayTraceReflect),
		// 镜面信号：光追端把第一次反弹的命中距离写在 alpha 里，时域累积额外做虚像重投影（反射内容移动时不糊）
		.signalType = static_cast<uint32_t>(TemporalAccumulate::SignalType::Specular),
		// 排除"没打中几何体、只打到天空"的哨兵值（见 RayTraceReflect.comp 的 hitDistance = ... : max(tMax, 1e-3)）
		.hitDistanceSentinel = std::max(1e-3f, state.option.rayTraceReflectParams.tMax)
	};

	_temporalAccumulate.Execute(
		cmd,
		source,
		data.gPosition,
		data.gNormal,
		data.gDepthStencil,
		data.gMotionVector,
		data.gPrevPosition,
		data.gPrevDepthStencil,
		target,
		moment,
		data.temporalAccumulateHistoryColorTexture,
		data.temporalAccumulateHistoryMomentTexture,
		params,
		state.camera.curUBO,
		state.camera.prevUBO,
		data.gMetallicRoughness,
		data.hitMotionTexture
	);

	cmd->SubmitToQueue();

	return true;
}

bool RayTraceReflectPass::DrawSpatialDenoising(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, FrameRenderData& data, RenderState& state)
{
	auto& source = data.temporalAccumulateColorTexture;
	auto& target = data.denoisedTexture;
	auto& moment = data.temporalAccumulateMomentTexture;

	if (!source || source->IsEmpty())
		return false;

	if (!target || target->IsEmpty())
		return false;

	AtrousBilateralFilter::Params params{
		.normalFactor = state.option.rayTraceReflectParams.normalFactor,
		.depthFactor = state.option.rayTraceReflectParams.depthFactor,
		.luminanceFactor = state.option.rayTraceReflectParams.luminanceFactor,
		.specularMode = 1
	};

	_spatialDenoisingFilter.Execute(
		cmd,
		source,
		data.gNormal,
		data.gDepthStencil,
		moment,
		target,
		data.spatialDenoisingTempTexture,
		params,
		state.camera.curUBO,
		state.camera.prevUBO,
		state.option.rayTraceReflectParams.filterCount,
		data.gMetallicRoughness		// 镜面信号：按粗糙度 / 命中距离限制滤波半径
	);

	cmd->SubmitToQueue();

	return true;
}


bool RayTraceReflectPass::DrawUpsample(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, FrameRenderData& data, RenderState& state)
{
	// 低分辨率降噪结果 → 全分辨率输出：联合双边上采样（按平面距离 / 法线拒绝跨边缘的点）。
	// 软件光追没有去调制，只做边缘感知的上采样
	if (!data.denoisedTexture || data.denoisedTexture->IsEmpty() || !data.outPutTexture || data.outPutTexture->IsEmpty())
		return false;

	// 降噪调试：上采样时域累积的调试热力图代替降噪结果（不重新调制），最终合成时替换场景颜色显示
	auto debugTexture = _temporalAccumulate.GetDebugTexture();
	const bool debugView = debugTexture != nullptr;

	_upsample.Execute(
		cmd,
		debugView ? debugTexture : data.denoisedTexture,
		data.gPosition,
		data.gNormal,
		data.gDepthStencil,
		data.gAlbedoOpacity,
		data.gMetallicRoughness,
		data.outPutTexture,
		debugView ? IndirectUpsample::Remodulation::None : IndirectUpsample::Remodulation::None,
		state.camera.curUBO,
		state.camera.prevUBO
	);

	cmd->SubmitToQueue();

	return true;
}

bool RayTraceReflectPass::DrawScale(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, FrameRenderData& data, RenderState& state)
{
	return true;
}

void RayTraceReflectPass::SetEnable(bool enable) const
{
	if (_enable == enable)
		return;
	_enable = enable;
	if (_enable)
		_firstDrawTemporal = true;
}

bool RayTraceReflectPass::BindGeneralData(ComputeBindingRecord& binding)
{
	if (!_buffers)
		return false;

	auto bindSSBO = [&binding](const BindingPoint& bp, const std::shared_ptr<StorageBlock>& ssbo) -> bool {
		if (!ssbo)
			return false;
		binding.SetStorageBlock(ssbo, bp);
		return true;
		};

	return bindSSBO(BindingPoint{ .binding = 0,.set = 0 }, _buffers->GetTraiangles())
		&& bindSSBO(BindingPoint{ .binding = 1,.set = 0 }, _buffers->GetTraiangleExt())
		&& bindSSBO(BindingPoint{ .binding = 2,.set = 0 }, _buffers->GetMeshmatData())
		&& bindSSBO(BindingPoint{ .binding = 3,.set = 0 }, _buffers->GetWorldBVHNode())
		&& bindSSBO(BindingPoint{ .binding = 4,.set = 0 }, _buffers->GetMeshBVHNode());
}

void RayTraceReflectPass::OnResize(uint32_t width, uint32_t height)
{
	// 渲染图按新尺寸重建，历史纹理是新分配的（内容未定义）：下一帧先清历史
	_firstDrawTemporal = true;
}
