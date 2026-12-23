#pragma once

#include "EngineExport.h"
#include "RenderPassBase.h"
#include "VulkanRenderEngine/Base/RayTracingPipeline.h"
#include "VulkanRenderEngine/Base/ComputePipeline.h"
#include "VulkanRenderEngine/RenderPass/RTCoreRayTraceGeneralPass.h"
#include "VulkanRenderEngine/RenderPass/RayTraceGeneralPass.h"
#include "VulkanRenderEngine/General/DDGIDef.h"

// DDGI 更新的公共流程：解析帧状态、清理重置探针、准备资源并把光线结果交给统一 Blend。
// 具体光线追踪由软件 BVH / 硬件 RT 子类实现。
class HY_ENGINE_API DDGIProbeUpdatePassBase : public RenderPassBase
{
public:
	virtual bool ShouldExecute(RenderGraph::FrameDataRegistry& registry, RenderState& state) override;
	virtual void Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry,
		const RenderGraph::PassFrameContext& ctx, RenderState& state) override;
	virtual void FrameBegin(RenderGraph::FrameDataRegistry& registry, RenderState& state) override;

	void SetSharedState(std::shared_ptr<DDGISharedState> sharedState);

protected:
	explicit DDGIProbeUpdatePassBase(const std::string& resetPath);

	virtual bool IsTraceReady() const = 0;
	virtual void TraceProbes(
		const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
		RenderGraph::FrameDataRegistry& registry,
		RenderState& state,
		const DDGIFrame& frame,
		const std::shared_ptr<Texture2D>& shadowAtlas,
		const std::shared_ptr<Texture2D>& rayData,
		const std::shared_ptr<Texture2D>& irradianceAtlas,
		const std::shared_ptr<Texture2D>& depthAtlas,
		const std::shared_ptr<Texture2D>& probeData,
		const std::shared_ptr<TextureCube>& skyCube,
		const std::shared_ptr<UniformBlock>& uniforms) = 0;

private:
	ComputePipeline _resetShader;
	std::shared_ptr<DDGISharedState> _sharedState;
};

// 软件光追：复用 RayTraceGeneralPass 构建的软件 BVH，compute shader 为每条探针射线遍历 BVH。
class HY_ENGINE_API DDGIProbeUpdatePass final : public DDGIProbeUpdatePassBase
{
public:
	explicit DDGIProbeUpdatePass(
		const std::string& computePath = "shader/DDGI/DDGIProbeUpdate.comp",
		const std::string& resetPath = "shader/DDGI/DDGIReset.comp");

	void SetGeneralBuffer(std::shared_ptr<RayTraceGeneralBuffer> buffer);

protected:
	bool IsTraceReady() const override;
	void TraceProbes(
		const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
		RenderGraph::FrameDataRegistry& registry,
		RenderState& state,
		const DDGIFrame& frame,
		const std::shared_ptr<Texture2D>& shadowAtlas,
		const std::shared_ptr<Texture2D>& rayData,
		const std::shared_ptr<Texture2D>& irradianceAtlas,
		const std::shared_ptr<Texture2D>& depthAtlas,
		const std::shared_ptr<Texture2D>& probeData,
		const std::shared_ptr<TextureCube>& skyCube,
		const std::shared_ptr<UniformBlock>& uniforms) override;

private:
	bool BindGeneralData(ComputeBindingRecord& binding);

	ComputePipeline _softwareRayTraceShader;
	std::shared_ptr<RayTraceGeneralBuffer> _buffers;
	uint32_t _rayWorkgroupSizeX = 64;
};

// 硬件光追：使用 TLAS + DDGI 专用 raygen / closest-hit。
class HY_ENGINE_API DDGIProbeUpdateRTCorePass final : public DDGIProbeUpdatePassBase
{
public:
	DDGIProbeUpdateRTCorePass(
		const std::string& raygenPath,
		const std::string& missPath,
		const std::string& closestHitPath,
		const std::string& anyHitPath,
		const std::string& intersectionPath,
		const std::string& callablePath,
		const std::string& resetPath = "shader/DDGI/DDGIReset.comp");

	void SetGeneralBuffer(std::shared_ptr<RTCoreRayTraceGeneralBuffer> buffer);

protected:
	bool IsTraceReady() const override;
	void TraceProbes(
		const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
		RenderGraph::FrameDataRegistry& registry,
		RenderState& state,
		const DDGIFrame& frame,
		const std::shared_ptr<Texture2D>& shadowAtlas,
		const std::shared_ptr<Texture2D>& rayData,
		const std::shared_ptr<Texture2D>& irradianceAtlas,
		const std::shared_ptr<Texture2D>& depthAtlas,
		const std::shared_ptr<Texture2D>& probeData,
		const std::shared_ptr<TextureCube>& skyCube,
		const std::shared_ptr<UniformBlock>& uniforms) override;

private:
	bool BindAccelerationStructure(RayTracingBindingRecord& binding);

	RayTracingPipeline _rayTraceShader;
	std::shared_ptr<RTCoreRayTraceGeneralBuffer> _buffers;
};
