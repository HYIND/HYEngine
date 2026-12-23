#pragma once

#include "EngineExport.h"
#include "RenderPassBase.h"
#include "VulkanRenderEngine/RenderPass/RayTraceGeneralPass.h"
#include "VulkanRenderEngine/Base/ComputePipeline.h"
#include "VulkanRenderEngine/General/AtrousBilateralFilter.h"
#include "VulkanRenderEngine/General/IndirectUpsample.h"
#include "VulkanRenderEngine/General/TemporalAccumulate.h"
#include "VulkanRenderEngine/General/IndirectSignalDenoiser.h"

class HY_ENGINE_API RayTraceGIPass :public RenderPassBase
{
public:
	RayTraceGIPass(const std::string& rayTraceComputerShaderPath);
	~RayTraceGIPass();

	virtual bool ShouldExecute(RenderGraph::FrameDataRegistry& registry, RenderState& state);
	virtual void Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state);
	virtual void FrameBegin(RenderGraph::FrameDataRegistry& registry, RenderState& state);
	virtual void OnResize(uint32_t width, uint32_t height) override;	// 历史纹理按新尺寸重新分配，下一帧清历史

	void SetGeneralBuffer(std::shared_ptr<RayTraceGeneralBuffer> buffer);

private:
	struct FrameRenderData
	{
		std::shared_ptr<Texture2D> gPosition;
		std::shared_ptr<Texture2D> gNormal;
		std::shared_ptr<Texture2D> gDepthStencil;

		std::shared_ptr<Texture2D> gAlbedoOpacity;
		std::shared_ptr<Texture2D> gMetallicRoughness;
		std::shared_ptr<Texture2D> atlasShadowMap;
		std::shared_ptr<Texture2D> ssaoMap;
		std::shared_ptr<Texture2D> gMotionVector;

		std::shared_ptr<Texture2D> gPrevPosition;
		std::shared_ptr<Texture2D> gPrevNormal;
		std::shared_ptr<Texture2D> gPrevDepthStencil;
		std::shared_ptr<Texture2D> entityId;		// 可选：当前帧表面物体 ID（没开编辑器实体 ID 功能时为空）
		std::shared_ptr<Texture2D> prevEntityId;	// 可选：上一帧表面物体 ID（与 entityId 同时有才生效）

		std::shared_ptr<Texture2D> outPutTexture;

		// 纯漫反射光追GI（软件BVH回退）：追踪结果与降噪资源（低分辨率）；镜面反射交给RTR/SSR，这里不再有specular通道
		// 降噪后联合双边上采样（软件光追不去调制，直接写回），合成到 outPutTexture（全分辨率）
		IndirectSignalDenoiser::Textures diffuse;
	};

	bool DrawRayTraceGI(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, FrameRenderData& data, RenderGraph::FrameDataRegistry& registry, RenderState& state);
	bool DrawDenoise(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, FrameRenderData& data, RenderState& state);
	bool DrawUpsample(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, FrameRenderData& data, RenderState& state);
	bool DrawScale(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, FrameRenderData& data, RenderState& state);

	void SetEnable(bool enable) const;

	bool BindGeneralData(ComputeBindingRecord& binding);

private:
	ComputePipeline _rayTraceShader;
	ComputePipeline _scaleShader;

	ComputeBindingRecord _scaleShaderBinding;

	mutable bool _enable;

	std::shared_ptr<RayTraceGeneralBuffer> _buffers;
	std::shared_ptr<UniformBlock> _RayTraceParamsUBO;

	// 纯漫反射GI的时域 + 空域降噪。SetEnable 是 const，要能重置历史
	mutable IndirectSignalDenoiser _diffuseDenoiser;
	IndirectUpsample _upsample;
};
