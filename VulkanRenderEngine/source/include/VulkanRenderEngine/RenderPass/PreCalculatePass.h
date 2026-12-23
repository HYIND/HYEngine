#pragma once

#include "EngineExport.h"
#include "glm\glm.hpp"
#include "VulkanRenderEngine/General/RenderItem.h"
#include "VulkanRenderEngine/General/RenderState.h"
#include "VulkanRenderEngine/General/IndirectDrawManager.h"
#include "RenderPassBase.h"
#include <vector>

class HY_ENGINE_API PreCalculatePass :public RenderPassBase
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
	// 注意：item.lodLevel 由 VKRenderer3D::UpdateLODLevels 在更早的阶段算好，这里只读结果。
	void AnlysisIndirectCommands(RenderState& state, std::vector<TransAndMaterialIndex>& staticMesh_TransformAndMaterialIndices,
		std::vector<AABB>& worldAABBs, std::vector<GeometryRenderData>& geometryRenderData);

	// 半透明 OIT 专用：和 AnlysisIndirectCommands 同样的全局索引逻辑，数据源是
	// transparentOneSideItems / transparentTwoSideItems，只在 OIT 模式下调用
	void AnlysisTransparentIndirectCommands(RenderState& state, std::vector<AABB>& worldAABBs, std::vector<GeometryRenderData>& geometryRenderData);

	// 第一人称叠加层专用：不做 HZB / 遮挡剔除，只产出全量 CPU 命令和几何数据（模型矩阵乘 firstPersonTransform）。
	// oneSide / twoSide 共用一份 geometryRenderData，firstInstance 按 oneSide 在前、twoSide 在后连续编号。
	// prevFirstPersonTransform 是上一帧的变形矩阵，prevModel = prevFirstPersonTransform * item.prevTransform。
	void AnlysisFPIndirectCommands(
		const glm::mat4& firstPersonTransform,
		const glm::mat4& prevFirstPersonTransform,
		std::vector<VKRenderObjectData::SceneStaticRenderData::StaticMeshItem>& oneSideItems,
		std::vector<VKRenderObjectData::SceneStaticRenderData::StaticMeshItem>& twoSideItems,
		std::vector<IndirectDrawCommand>& oneSideCommands,
		std::vector<IndirectDrawCommand>& twoSideCommands,
		std::vector<GeometryRenderData>& geometryRenderData);

	// 给一张 shadow map 拼命令块：以主视图命令为模板整条照抄（firstInstance / instanceCount
	// 必须保留，它们指向共享的 per-instance SSBO），只把三个几何字段换成该 view 自己的选级结果。
	// 级来自 ShadowViewDrawData::oneSideItemLodLevels / twoSideItemLodLevels，由
	// VKRenderer3D::UpdateLODLevels 预先算好，这里只查表。
	void FillShadowViewCommands(RenderState& state, ShadowViewDrawData& view);
};
