#pragma once

#include "glm\glm.hpp"
#include "VulkanRenderEngine/General/RenderItem.h"
#include "VulkanRenderEngine/General/RenderState.h"
#include "VulkanRenderEngine/General/IndirectDrawManager.h"
#include "RenderPassBase.h"
#include <vector>

class PreCalculatePass :public RenderPassBase
{
public:
	PreCalculatePass();
	~PreCalculatePass();

	virtual void Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state);

public:
	void Execute(const std::shared_ptr<VKWrapper::VKCommandBuffer> cmd, RenderState& state);

private:
	// geometryRenderData：全局索引、含prevTransform，覆盖全部不透明物体（不管可见性），
	// 下标与 staticMesh_OneSideCommand/TwoSideCommand 的 firstInstance 对齐
	void AnlysisIndirectCommands(RenderState& state, std::vector<TransAndMaterialIndex>& staticMesh_TransformAndMaterialIndices,
		std::vector<AABB>& worldAABBs, std::vector<GeometryRenderData>& geometryRenderData);
};
