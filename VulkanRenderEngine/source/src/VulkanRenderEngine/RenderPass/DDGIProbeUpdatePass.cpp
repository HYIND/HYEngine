#include "vkstdafx.h"
#include "VulkanRenderEngine/General/RenderHelper.h"
#include "VulkanRenderEngine/General/AreaLightTextureManager.h"
#include "VulkanRenderEngine/RenderPass/DDGIProbeUpdatePass.h"
#include "VulkanRenderEngine/General/IndirectDrawManager.h"
#include "VulkanRenderEngine/General/IndirectLightingPolicy.h"
#include "VulkanRenderEngine/GlobalConfig.h"

namespace
{
	using DDGIFramePtr = std::shared_ptr<const DDGIFrame>;
	constexpr const char* kFrameKey = "ddgiUpdateFrame";

	std::shared_ptr<TextureCube> SelectDDGISkyCube(const RenderState& state)
	{
		const IBLResources ibl = SelectIBLResources(state);
		if (ibl.skyCube && !ibl.skyCube->IsEmpty())
			return ibl.skyCube;
		if (state.skyAtmosphereParams.hasSkyAtmospherePreData
			&& state.skyAtmosphereParams.skyCube && !state.skyAtmosphereParams.skyCube->IsEmpty())
			return state.skyAtmosphereParams.skyCube;
		if (state.option.flags.skyboxOn
			&& state.skyboxParams.skyCube && !state.skyboxParams.skyCube->IsEmpty())
			return state.skyboxParams.skyCube;
		return nullptr;
	}
}

DDGIProbeUpdatePassBase::DDGIProbeUpdatePassBase(const std::string& resetPath)
{
	ComputePipelineConfig resetConfig;
	resetConfig.computePath = resetPath;
	DDGIAddLayoutDefines(resetConfig);
	resetConfig
		.AddStorageImage(0)		// probeData
		.AddStorageImage(1)		// probeStats
		.AddStorageBuffer(2);	// 重置列表（[0] = 数量）
	if (resetConfig.Validate())
		_resetShader.Create(resetConfig);
}

bool DDGIProbeUpdatePassBase::ShouldExecute(RenderGraph::FrameDataRegistry&, RenderState& state)
{
	return GetIndirectLightingPolicy(state).RunsDDGI() && _sharedState != nullptr && IsTraceReady();
}

void DDGIProbeUpdatePassBase::FrameBegin(RenderGraph::FrameDataRegistry& registry, RenderState& state)
{
	registry.Store(kFrameKey, DDGIFramePtr{});
	if (!ShouldExecute(registry, state))
		return;
	registry.Store(kFrameKey, _sharedState->Resolve(state));
}

void DDGIProbeUpdatePassBase::Execute(
	RenderGraph::PassFrameCmdContext& cmdCtx,
	RenderGraph::FrameDataRegistry& registry,
	const RenderGraph::PassFrameContext& ctx,
	RenderState& state)
{
	if (!ShouldExecute(registry, state))
		return;

	auto* framePtr = registry.TryLoad<DDGIFramePtr>(kFrameKey);
	if (!framePtr || !*framePtr)
		return;
	const DDGIFrame& frame = **framePtr;
	registry.Store(kFrameKey, DDGIFramePtr{});
	if (!frame.enabled || (frame.updateCount == 0 && frame.resetCount == 0))
		return;

	auto rayData = ctx.GetOutput(0);
	auto shadowAtlas = ctx.GetInput(0);
	auto irradianceAtlas = ctx.GetPersitent(0);
	auto depthAtlas = ctx.GetPersitent(1);
	auto probeData = ctx.GetPersitent(2);
	auto probeStats = ctx.GetPersitent(3);
	if (!rayData || rayData->IsEmpty()
		|| !shadowAtlas || shadowAtlas->IsEmpty()
		|| !irradianceAtlas || irradianceAtlas->IsEmpty()
		|| !depthAtlas || depthAtlas->IsEmpty()
		|| !probeData || probeData->IsEmpty()
		|| !probeStats || probeStats->IsEmpty())
		return;

	auto cmd = cmdCtx.GetCmd();
	if (frame.resetCount > 0 && frame.resetList)
	{
		probeData->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);
		probeStats->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);

		ComputeBindingRecord resetBinding;
		resetBinding.SetStorageImage(probeData, vk::ImageAspectFlagBits::eColor, 0);
		resetBinding.SetStorageImage(probeStats, vk::ImageAspectFlagBits::eColor, 1);
		resetBinding.SetStorageBlock(frame.resetList, 2);
		_resetShader.Bind(cmd, resetBinding);
		cmd->dispatch((frame.resetCount + 63) / 64, 1, 1);
	}

	if (frame.updateCount == 0)
	{
		cmd->SubmitToQueue();
		return;
	}

	auto skyCube = SelectDDGISkyCube(state);
	DDGIUniforms uniformData = frame.uniforms;
	uniformData.flags.y = skyCube ? 1u : 0u;
	auto uniforms = DDGIMakeHostBlock<UniformBlock>(&uniformData, sizeof(uniformData));

	rayData->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Write);
	irradianceAtlas->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);
	depthAtlas->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);
	probeData->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);
	if (frame.resetCount > 0)
	{
		const auto nextStage = GlobalConfig::RTCoreEnable
			? vk::PipelineStageFlagBits::eRayTracingShaderKHR
			: vk::PipelineStageFlagBits::eComputeShader;
		cmd->pipelineBarrier(
			vk::PipelineStageFlagBits::eComputeShader,
			nextStage,
			vk::MemoryBarrier(vk::AccessFlagBits::eShaderWrite, vk::AccessFlagBits::eShaderRead));
	}

	TraceProbes(cmd, registry, state, frame, shadowAtlas, rayData, irradianceAtlas, depthAtlas, probeData, skyCube, uniforms);
	cmd->SubmitToQueue();
}

void DDGIProbeUpdatePassBase::SetSharedState(std::shared_ptr<DDGISharedState> sharedState)
{
	_sharedState = std::move(sharedState);
}

DDGIProbeUpdatePass::DDGIProbeUpdatePass(const std::string& computePath, const std::string& resetPath)
	: DDGIProbeUpdatePassBase(resetPath)
{
	ComputePipelineConfig config;
	config.computePath = computePath;
	const uint32_t requestedWorkgroupSize = GlobalConfig::Global_WorkSize_X * GlobalConfig::Global_WorkSize_Y;
	_rayWorkgroupSizeX = std::clamp(requestedWorkgroupSize, 1u, DDGIAtlasLayout::RaysPerProbe);
	config.AddDefineMacro("work_size_x", _rayWorkgroupSizeX);
	config.AddDefineMacro("Max_Recursive_Depth", GlobalConfig::RayTrace_Max_Recursive_Depth);
	DDGIAddLayoutDefines(config);
	config
		.AddCameraUnifromDataBinding()
		.AddLightDataBinding()
		.AddBindlessMaterialTextureBinding()
		.AddStorageBuffer(0)		// triangles
		.AddStorageBuffer(1)		// triangle extensions
		.AddStorageBuffer(2)		// mesh + material data
		.AddStorageBuffer(3)		// world BVH
		.AddStorageBuffer(4)		// mesh BVH
		.AddUnifromBuffer(5)		// DDGI uniforms
		.AddStorageBuffer(6)		// volume table
		.AddStorageImage(7)		// rayData
		.AddUnifromTexture(8)	// irradiance atlas
		.AddUnifromTexture(9)	// depth atlas
		.AddUnifromTexture(10)	// probeData
		.AddUnifromTexture(11)	// shadow atlas
		.AddStorageBuffer(12)	// update list
		.AddStorageBuffer(13)	// probe info
		.AddUnifromTexture(15);	// sky cube
	if (config.Validate())
		_softwareRayTraceShader.Create(config);
}

void DDGIProbeUpdatePass::SetGeneralBuffer(std::shared_ptr<RayTraceGeneralBuffer> buffer)
{
	_buffers = std::move(buffer);
}

bool DDGIProbeUpdatePass::IsTraceReady() const
{
	return _buffers != nullptr && _softwareRayTraceShader.IsValid();
}

bool DDGIProbeUpdatePass::BindGeneralData(ComputeBindingRecord& binding)
{
	if (!_buffers)
		return false;

	auto bindSSBO = [&binding](const BindingPoint& bp, const std::shared_ptr<StorageBlock>& ssbo) -> bool {
		if (!ssbo)
			return false;
		binding.SetStorageBlock(ssbo, bp);
		return true;
		};

	return bindSSBO(BindingPoint{ .binding = 0, .set = 0 }, _buffers->GetTraiangles())
		&& bindSSBO(BindingPoint{ .binding = 1, .set = 0 }, _buffers->GetTraiangleExt())
		&& bindSSBO(BindingPoint{ .binding = 2, .set = 0 }, _buffers->GetMeshmatData())
		&& bindSSBO(BindingPoint{ .binding = 3, .set = 0 }, _buffers->GetWorldBVHNode())
		&& bindSSBO(BindingPoint{ .binding = 4, .set = 0 }, _buffers->GetMeshBVHNode());
}

void DDGIProbeUpdatePass::TraceProbes(
	const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
	RenderGraph::FrameDataRegistry&,
	RenderState& state,
	const DDGIFrame& frame,
	const std::shared_ptr<Texture2D>& shadowAtlas,
	const std::shared_ptr<Texture2D>& rayData,
	const std::shared_ptr<Texture2D>& irradianceAtlas,
	const std::shared_ptr<Texture2D>& depthAtlas,
	const std::shared_ptr<Texture2D>& probeData,
	const std::shared_ptr<TextureCube>& skyCube,
	const std::shared_ptr<UniformBlock>& uniforms)
{
	ComputeBindingRecord binding;
	if (!BindGeneralData(binding) || !frame.volumeTable || !frame.updateList || !frame.probeInfo)
	{
		std::cout << "[ DDGI soft trace ] Required geometry or probe buffers are missing; skipping probe trace.\n";
		return;
	}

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
	binding.SetUniformBlock(uniforms, 5);
	binding.SetStorageBlock(frame.volumeTable, 6);
	binding.SetStorageImage(rayData, vk::ImageAspectFlagBits::eColor, 7);
	binding.SetUniformTexture(irradianceAtlas, vk::ImageAspectFlagBits::eColor, 8);
	binding.SetUniformTexture(depthAtlas, vk::ImageAspectFlagBits::eColor, 9);
	binding.SetUniformTexture(probeData, vk::ImageAspectFlagBits::eColor, 10);
	binding.SetUniformTexture(shadowAtlas, vk::ImageAspectFlagBits::eDepth, 11);
	binding.SetStorageBlock(frame.updateList, 12);
	binding.SetStorageBlock(frame.probeInfo, 13);
	if (skyCube)
		binding.SetUniformTextureCube(skyCube, vk::ImageAspectFlagBits::eColor, 15);

	_softwareRayTraceShader.Bind(cmd, binding);
	const uint32_t groupsX = (DDGIAtlasLayout::RaysPerProbe + _rayWorkgroupSizeX - 1) / _rayWorkgroupSizeX;
	cmd->dispatch(groupsX, frame.updateCount, 1);
}

DDGIProbeUpdateRTCorePass::DDGIProbeUpdateRTCorePass(
	const std::string& raygenPath,
	const std::string& missPath,
	const std::string& closestHitPath,
	const std::string& anyHitPath,
	const std::string& intersectionPath,
	const std::string& callablePath,
	const std::string& resetPath)
	: DDGIProbeUpdatePassBase(resetPath)
{
	RayTracingPipelineConfig config;
	config.raygenPath = raygenPath;
	config.missPath = missPath;
	config.extraMissPaths = { "shader/RTCoreRayTrace/ShadowMiss.rmiss" };
	config.closestHitPath = closestHitPath;
	config.anyHitPath = anyHitPath;
	config.intersectionPath = intersectionPath;
	config.callablePath = callablePath;
	DDGIAddLayoutDefines(config);
	config
		.AddLightDataBinding()
		.AddBindlessMaterialTextureBinding()
		.AddAccelerationStructure(0)
		.AddStorageBuffer(1)
		.AddStorageBuffer(2)
		.AddStorageBuffer(3)
		.AddStorageBuffer(4)
		.AddUnifromBuffer(5)
		.AddStorageBuffer(6)
		.AddStorageImage(7)
		.AddUnifromTexture(8)
		.AddUnifromTexture(9)
		.AddUnifromTexture(10)
		.AddStorageBuffer(12)
		.AddStorageBuffer(13)
		.AddUnifromTexture(15);
	if (config.Validate())
		_rayTraceShader.Create(config);
}

void DDGIProbeUpdateRTCorePass::SetGeneralBuffer(std::shared_ptr<RTCoreRayTraceGeneralBuffer> buffer)
{
	_buffers = std::move(buffer);
}

bool DDGIProbeUpdateRTCorePass::IsTraceReady() const
{
	return _buffers != nullptr && _rayTraceShader.IsValid();
}

bool DDGIProbeUpdateRTCorePass::BindAccelerationStructure(RayTracingBindingRecord& binding)
{
	if (!_buffers)
		return false;

	binding.SetAccelerationStructure(_buffers->GetAccelerationStructure(), 0);
	binding.SetStorageBlock(_buffers->GetInstancesInfosBlock(), 3);
	binding.SetStorageBlock(IndirectDrawManager::Instance()->GetVertexBlock(), 1);
	binding.SetStorageBlock(IndirectDrawManager::Instance()->GetIndexBlock(), 2);
	auto skinnedVertexBlock = _buffers->GetSkinnedVertexBlock();
	binding.SetStorageBlock(skinnedVertexBlock ? skinnedVertexBlock : IndirectDrawManager::Instance()->GetVertexBlock(), 4);
	return true;
}

void DDGIProbeUpdateRTCorePass::TraceProbes(
	const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
	RenderGraph::FrameDataRegistry& registry,
	RenderState& state,
	const DDGIFrame& frame,
	const std::shared_ptr<Texture2D>&,
	const std::shared_ptr<Texture2D>& rayData,
	const std::shared_ptr<Texture2D>& irradianceAtlas,
	const std::shared_ptr<Texture2D>& depthAtlas,
	const std::shared_ptr<Texture2D>& probeData,
	const std::shared_ptr<TextureCube>& skyCube,
	const std::shared_ptr<UniformBlock>& uniforms)
{
	auto& binding = registry.Get<RayTracingBindingRecord>("binding");
	if (!BindAccelerationStructure(binding))
		return;

	binding.SetLightStorageData(
		state.lights.ssbo_dirLightMeta,
		state.lights.ssbo_dirLightCascade,
		state.lights.ssbo_pointLightMeta,
		state.lights.ssbo_spotLightMeta,
		state.lights.ssbo_dirLightCascadeDistances,
		state.lights.ssbo_areaLightMeta,
		RenderHelper::GetLTCMat(),
		RenderHelper::GetLTCAmp(), AreaLightTextureManager::Instance(), state.lights.areaShadowEvsmAtlas);
	binding.SetBindlessMaterialTexture(IndirectDrawManager::Instance()->GetMaterialSSBO(), BindlessTextureManager::Instance());
	binding.SetUniformBlock(uniforms, 5);
	binding.SetStorageBlock(frame.volumeTable, 6);
	binding.SetStorageImage(rayData, vk::ImageAspectFlagBits::eColor, 7);
	binding.SetUniformTexture(irradianceAtlas, vk::ImageAspectFlagBits::eColor, 8);
	binding.SetUniformTexture(depthAtlas, vk::ImageAspectFlagBits::eColor, 9);
	binding.SetUniformTexture(probeData, vk::ImageAspectFlagBits::eColor, 10);
	binding.SetStorageBlock(frame.updateList, 12);
	binding.SetStorageBlock(frame.probeInfo, 13);
	if (skyCube)
		binding.SetUniformTextureCube(skyCube, vk::ImageAspectFlagBits::eColor, 15);

	_rayTraceShader.Bind(cmd, binding);
	auto regions = _rayTraceShader.GetSBTData();
	cmd->traceRaysKHR(regions.raygenRegion, regions.missRegion, regions.hitRegion, regions.callableRegion,
		DDGIAtlasLayout::RaysPerProbe, 1, frame.updateCount);
}
