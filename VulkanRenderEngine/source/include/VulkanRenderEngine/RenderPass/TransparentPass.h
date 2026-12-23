#pragma once

#include "EngineExport.h"
#include "VulkanRenderEngine/Base/GraphicsPipeline.h"
#include "VulkanRenderEngine/Base/DynamicBlock.h"
#include "VulkanRenderEngine/General/RenderState.h"
#include "RenderPassBase.h"

#include "VulkanRenderEngine/General/RenderItem.h"

class HY_ENGINE_API TransparentPass : public RenderPassBase
{
public:
	TransparentPass(
		const std::string& vertexShaderPath,
		const std::string& fragmentShaderPath,
		const std::string& oitVertexShaderPath,
		const std::string& oitFragmentShaderPath,
		const std::string& oitCompositeVertexShaderPath,
		const std::string& oitCompositeFragmentShaderPath
	);
	virtual ~TransparentPass() = default;

	virtual bool ShouldExecute(RenderGraph::FrameDataRegistry& registry, RenderState& state) override;
	virtual void FrameBegin(RenderGraph::FrameDataRegistry& registry, RenderState& state) override;
	virtual void Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state) override;
	virtual void FrameEnd(RenderGraph::FrameDataRegistry& registry, RenderState& state) override;

private:
	// Sorted 模式：static + skinned 半透明物体合并统一按全局深度排序，逐物体绘制时按来源
	// （static/skinned）和正反面（GetTwoSided）分别切换绑定和 cull mode。
	// 合并排序是必须的：如果 static 和 skinned 分开绘制（先画完一批再画另一批），
	// 交错在不同深度的物体（例如 one-two-one 这种顺序）混合结果会不对
	struct SortedEntry
	{
		bool isSkinned = false;
		bool isTwoSided = false;
		IndirectDrawCommand command;	// 已经带正确 firstInstance（static: 紧凑下标；skinned: SkinnedPass 产出的全局下标）
	};
	void PrepareSortedItems(RenderState& state);
	void ExecuteSorted(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state);
	void ExecuteOit(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state);

	void UploadStaticData(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd);
	bool HasDrawableItems(RenderState& state) const;

private:
	std::shared_ptr<GraphicsPipeline> _sortedShader;		// Sorted：单附件前向着色
	std::shared_ptr<GraphicsPipeline> _oitShader;			// OIT：accum + reveal 两个附件
	std::shared_ptr<GraphicsPipeline> _oitCompositeShader;	// OIT：全屏合成

	std::shared_ptr<StorageBlock> _renderDataBlock;			// static 网格的 curTransform/prevTransform/materialIndex
	std::vector<GeometryRenderData> _renderData;			// 紧凑重编号后的 static GeometryRenderData（上传给 _renderDataBlock）
	std::vector<SortedEntry> _sortedEntries;				// static+skinned 合并后，按全局深度由远到近排好序的绘制条目
};
