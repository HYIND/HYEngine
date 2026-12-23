#pragma once

#include "EngineExport.h"
#include "vkstdafx.h"
#include "VulkanRenderEngine/Base/ComputePipeline.h"
#include "VulkanRenderEngine/Base/GraphicsPipeline.h"
#include "VulkanRenderEngine/General/RenderItem.h"
#include "VulkanRenderEngine/General/RenderState.h"
#include "VulkanRenderEngine/General/IndirectDrawManager.h"
#include "RenderPassBase.h"

class HY_ENGINE_API HZBPass :public RenderPassBase
{
public:
	HZBPass(
		const std::string& depthVertexShaderPath,
		const std::string& depthfragmentShaderPath,
		const std::string& HZBComputerShaderPath,
		const std::string& occlusionCullingComputerShaderPath,
		const std::string& occlusionCullingCompactComputerShaderPath
	);

	~HZBPass();

	virtual void FrameBegin(RenderGraph::FrameDataRegistry& registry, RenderState& state);
	virtual void Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state);
	virtual void FrameEnd(RenderGraph::FrameDataRegistry& registry, RenderState& state);

	uint32_t GetMaxLevel() const;

private:
	void DrawDepthMap(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderGraph::FrameDataRegistry& registry, std::shared_ptr<Texture2D>& depthMap, RenderState& state);
	void DrawHZB(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderGraph::FrameDataRegistry& registry, std::shared_ptr<Texture2D>& depthMap, std::shared_ptr<Texture2D>& HZBMap, std::shared_ptr<Texture2D>& HZBMinMap, RenderState& state);
	void GetOpaqueOcclusionCulling(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderGraph::FrameDataRegistry& registry, std::shared_ptr<Texture2D>& HZBMap, RenderState& state);
	void GetTransparentOcclusionCulling(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderGraph::FrameDataRegistry& registry, std::shared_ptr<Texture2D>& HZBMap, RenderState& state);

private:
	void GetSortedTransparentOcclusionCulling(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderGraph::FrameDataRegistry& registry, std::shared_ptr<Texture2D>& HZBMap, RenderState& state);
	void GetOitTransparentOcclusionCulling(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderGraph::FrameDataRegistry& registry, std::shared_ptr<Texture2D>& HZBMap, RenderState& state);

	void DispatchCompactOcclusionCulling(
		const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
		std::shared_ptr<Texture2D>& HZBMap,
		RenderState& state,
		size_t count,
		uint32_t globalOffset,
		const std::shared_ptr<StorageBlock>& worldAABB,
		const std::shared_ptr<StorageBlock>& sourceCommand,
		std::shared_ptr<IndirectBufferBlock>& compactedCommand,
		std::shared_ptr<IndirectBufferBlock>& drawCount);

private:
	std::shared_ptr<GraphicsPipeline> _depthShader;
	std::shared_ptr<ComputePipeline> _HZBShader;
	std::shared_ptr<ComputePipeline> _occlusionCullShader;
	// 不透明物体的 GPU 压缩绘制剔除：视锥+遮挡一次做完，原子压缩输出可见命令，见 GetOpaqueOcclusionCulling
	std::shared_ptr<ComputePipeline> _occlusionCullCompactShader;
	uint32_t _maxLevel = 7;
};
