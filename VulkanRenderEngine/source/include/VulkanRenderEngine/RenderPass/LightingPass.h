#pragma once

#include "EngineExport.h"
#include "vkstdafx.h"
#include "VulkanRenderEngine/Base/ComputePipeline.h"
#include "VulkanRenderEngine/General/RenderState.h"
#include "VulkanRenderEngine/Base/Texture2D.h"
#include "RenderPassBase.h"

class HY_ENGINE_API LightingPass :public RenderPassBase
{
public:
	LightingPass(const std::string& computeShaderPath);
	~LightingPass();
	virtual void FrameBegin(RenderGraph::FrameDataRegistry& registry, RenderState& state);;
	virtual void Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state);

private:
	ComputePipeline _shader;
};
