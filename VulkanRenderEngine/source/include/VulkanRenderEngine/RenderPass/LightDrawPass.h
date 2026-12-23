#pragma once

#include "EngineExport.h"
#include "glm\glm.hpp"
#include "VulkanRenderEngine/Base/GraphicsPipeline.h"
#include "VulkanRenderEngine/Base/Light.h"
#include "VulkanRenderEngine/General/RenderState.h"
#include "VulkanRenderEngine/Base/DynamicBlock.h"
#include "./RenderPassBase.h"

class HY_ENGINE_API LightDrawPass :public RenderPassBase
{
public:
	LightDrawPass(const std::string& vertexShaderPath, const std::string& fragmentShaderPath);
	virtual ~LightDrawPass() = default;
	virtual bool ShouldExecute(RenderGraph::FrameDataRegistry& registry, RenderState& state);
	virtual void FrameBegin(RenderGraph::FrameDataRegistry& registry, RenderState& state);;
	virtual void Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state);

private:
	GraphicsPipeline _shader;

	std::shared_ptr<VertexBufferBlock> _vertexBuffer;
	std::shared_ptr<IndexBufferBlock> _indexBuffer;

	IndirectDrawCommand _cubeCommandTemplate;
	IndirectDrawCommand _sphereCommandTemplate;
};