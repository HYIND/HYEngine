#include "vkstdafx.h"
#include "VulkanRenderEngine/RenderPass/GeometryPass.h"
#include "VulkanRenderEngine/General/RenderHelper.h"
#include "VulkanRenderEngine/General/IndirectLightingPolicy.h"
#include "VulkanRenderEngine/RenderPass/VolumeCalculatePass.h"
#include "VulkanRenderEngine/General/IndirectDrawManager.h"
#include "VulkanRenderEngine/GlobalConfig.h"

#include <iostream>

namespace
{
	// optimal tiling 下同时支持颜色附件、采样、storage（见 GeometryPass.h 的说明）才用 preferred，否则回退
	vk::Format PickGBufferFormat(vk::Format preferred, vk::Format fallback)
	{
		const auto physicalDevice = VKCONTEXT->GetDevice()->GetPhysicalDevice();
		const vk::FormatFeatureFlags features = physicalDevice.getFormatProperties(preferred).optimalTilingFeatures;
		const vk::FormatFeatureFlags required =
			vk::FormatFeatureFlagBits::eColorAttachment | vk::FormatFeatureFlagBits::eSampledImage | vk::FormatFeatureFlagBits::eStorageImage;
		return (features & required) == required ? preferred : fallback;
	}

	// 编辑器的实体 ID 附件：整数格式不能混合，只写 R
	void AddEntityIdAttachment(GraphicsPipelineConfig& config)
	{
		const auto state = vk::PipelineColorBlendAttachmentState()
			.setBlendEnable(vk::False)
			.setColorWriteMask(vk::ColorComponentFlagBits::eR);
		config.AddColorAttachment(GeometryPass::GetEntityIdFormat(), state);
		config.AddDefineMacro("EDITOR_ENTITY_ID");
	}

	constexpr const char* kTransparentIdFragmentShader = "shader/editor/transparentId.fs";

	// 透明物体写实体 ID：只有 R32_UINT 一个附件；深度测试 + 写入（临时深度，不碰 gDepthStencil）
	std::shared_ptr<GraphicsPipeline> CreateTransparentIdPipeline(const std::string& vertexPath, bool skinned)
	{
		auto pipeline = std::make_shared<GraphicsPipeline>();

		GraphicsPipelineConfig config;
		config.vertexPath = vertexPath;
		config.fragmentPath = kTransparentIdFragmentShader;
		config.AddVertexInputAttributeDescription(StaticMesh::GetVertexInputAttributeDescription());
		config.AddVertexInputBindingDescription(StaticMesh::GetVertexInputBindingDescription());
		config.AddDefineMacro("EDITOR_ENTITY_ID");
		config.AddDefineMacro("EDITOR_TRANSPARENT_PICK_OPACITY", GeometryPass::TransparentPickOpacity);

		const auto state = vk::PipelineColorBlendAttachmentState()
			.setBlendEnable(vk::False)
			.setColorWriteMask(vk::ColorComponentFlagBits::eR);
		config.AddColorAttachment(GeometryPass::GetEntityIdFormat(), state);
		config.SetDepthStencilAttachmentFormat(vk::Format::eD24UnormS8Uint);
		config.SetDepthTest(true, true, vk::CompareOp::eLess);

		config
			.AddBindlessMaterialTextureBinding()
			.AddCameraUnifromDataBinding()
			.AddStorageBuffer(2);
		if (skinned)
			config.AddStorageBuffer(3).AddStorageBuffer(4);		// 蒙皮 VS 声明了 motion 数据、上一帧顶点，就要绑
		config.AddDynamicState(vk::DynamicState::eCullMode);

		if (config.Validate())
			pipeline->Create(config);
		return pipeline;
	}
}

bool GeometryPass::HasEntityIdOutput()
{
	return GlobalConfig::EditorViewportFeatures;
}

vk::Format GeometryPass::GetNormalFormat()
{
	if constexpr (!GlobalConfig::OctahedralGBufferNormals)
		return vk::Format::eR16G16B16A16Sfloat;
	static const vk::Format format = PickGBufferFormat(vk::Format::eR16G16Unorm,
		PickGBufferFormat(vk::Format::eR16G16Sfloat, vk::Format::eR16G16B16A16Sfloat));
	return format;
}

vk::Format GeometryPass::GetMotionVectorFormat()
{
	static const vk::Format format = PickGBufferFormat(vk::Format::eR16G16Sfloat, vk::Format::eR16G16B16A16Sfloat);
	return format;
}

vk::Format GeometryPass::GetEmissionFormat()
{
	static const vk::Format format = PickGBufferFormat(vk::Format::eB10G11R11UfloatPack32, vk::Format::eR16G16B16A16Sfloat);
	return format;
}

GeometryPass::GeometryPass(
	const std::string& staticMeshVertexShaderPath,
	const std::string& staticMeshFragmentShaderPath,
	const std::string& skinnedMeshVertexShaderPath
)
{
	_hasEntityId = HasEntityIdOutput();

	{
		_staticShader = std::make_shared<GraphicsPipeline>();

		GraphicsPipelineConfig config;
		config.vertexPath = staticMeshVertexShaderPath;
		config.fragmentPath = staticMeshFragmentShaderPath;

		config.AddVertexInputAttributeDescription(StaticMesh::GetVertexInputAttributeDescription());
		config.AddVertexInputBindingDescription(StaticMesh::GetVertexInputBindingDescription());

		config.AddColorAttachment(vk::Format::eR32G32B32A32Sfloat);
		config.AddColorAttachment(GetNormalFormat());
		config.AddColorAttachment(vk::Format::eR8G8B8A8Unorm);
		config.AddColorAttachment(GetMaterialFormat());
		config.AddColorAttachment(GetMotionVectorFormat());		// gMotionVector
		config.AddColorAttachment(GetEmissionFormat());			// gEmission
		if (_hasEntityId)
			AddEntityIdAttachment(config);						// gEntityId（编辑器）

		config.SetDepthStencilAttachmentFormat(vk::Format::eD24UnormS8Uint);

		config
			.AddBindlessMaterialTextureBinding()
			.AddCameraUnifromDataBinding()
			.AddStorageBuffer(2);

		config.AddDynamicState(vk::DynamicState::eCullMode);

		if (config.Validate())
			_staticShader->Create(config);
	}

	{
		_skinnedShader = std::make_shared<GraphicsPipeline>();

		GraphicsPipelineConfig config;
		config.vertexPath = skinnedMeshVertexShaderPath;
		config.fragmentPath = staticMeshFragmentShaderPath;

		config.AddVertexInputAttributeDescription(StaticMesh::GetVertexInputAttributeDescription());
		config.AddVertexInputBindingDescription(StaticMesh::GetVertexInputBindingDescription());

		config.AddColorAttachment(vk::Format::eR32G32B32A32Sfloat);
		config.AddColorAttachment(GetNormalFormat());
		config.AddColorAttachment(vk::Format::eR8G8B8A8Unorm);
		config.AddColorAttachment(GetMaterialFormat());
		config.AddColorAttachment(GetMotionVectorFormat());		// gMotionVector
		config.AddColorAttachment(GetEmissionFormat());			// gEmission
		if (_hasEntityId)
			AddEntityIdAttachment(config);						// gEntityId（编辑器）

		config.SetDepthStencilAttachmentFormat(vk::Format::eD24UnormS8Uint);

		config
			.AddBindlessMaterialTextureBinding()
			.AddCameraUnifromDataBinding()
			.AddStorageBuffer(2)
			.AddStorageBuffer(3)
			.AddStorageBuffer(4);

		config.AddDynamicState(vk::DynamicState::eCullMode);

		if (config.Validate())
			_skinnedShader->Create(config);
	}

	// 编辑器：透明物体写实体 ID（顶点着色器和 G-Buffer 用同一套）
	if (_hasEntityId)
	{
		_transparentIdStaticShader = CreateTransparentIdPipeline(staticMeshVertexShaderPath, false);
		_transparentIdSkinnedShader = CreateTransparentIdPipeline(skinnedMeshVertexShaderPath, true);
	}
}

GeometryPass::~GeometryPass()
{}

DynamicRenderInfo GeometryPass::GenerateDynamicRenderInfo(
	RenderState& state,
	std::shared_ptr<Texture2D>& gPosition,
	std::shared_ptr<Texture2D>& gNormal,
	std::shared_ptr<Texture2D>& gAlbedoOpacity,
	std::shared_ptr<Texture2D>& gMetallicRoughnessMap,
	std::shared_ptr<Texture2D>& gMotionVectorMap,
	std::shared_ptr<Texture2D>& gEmission,
	std::shared_ptr<Texture2D>& gDepthStencilMap,
	const std::shared_ptr<Texture2D>& gEntityId
)
{
	DynamicRenderInfo info;
	info
		.SetRenderArea(state.framebuffer.width, state.framebuffer.height)
		.AddColorAttachment(gPosition->GetImageView(vk::ImageAspectFlagBits::eColor))
		.AddColorAttachment(gNormal->GetImageView(vk::ImageAspectFlagBits::eColor))
		.AddColorAttachment(gAlbedoOpacity->GetImageView(vk::ImageAspectFlagBits::eColor))
		.AddColorAttachment(gMetallicRoughnessMap->GetImageView(vk::ImageAspectFlagBits::eColor))
		.AddColorAttachment(gMotionVectorMap->GetImageView(vk::ImageAspectFlagBits::eColor))
		.AddColorAttachment(gEmission->GetImageView(vk::ImageAspectFlagBits::eColor));
	// 清屏值全 0：按 uint 解释就是 0 = 没有物体
	if (gEntityId)
		info.AddColorAttachment(gEntityId->GetImageView(vk::ImageAspectFlagBits::eColor));
	info.AddDepthStencilAttachment(gDepthStencilMap->GetImageView(vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eDepth));
	return info;
}

void GeometryPass::FrameBegin(RenderGraph::FrameDataRegistry& registry, RenderState& state)
{}

void GeometryPass::Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state)
{

	auto gPosition = ctx.GetOutput(0);
	auto gNormal = ctx.GetOutput(1);
	auto gDepthStencil = ctx.GetFrameLocal(0);

	auto gAlbedoOpacity = ctx.GetOutput(2);
	auto gMetallicRoughness = ctx.GetOutput(3);
	auto gMotionVector = ctx.GetOutput(4);
	auto gEmission = ctx.GetOutput(5);

	// 管线带了实体 ID 附件，渲染图就必须给第 7 个输出（见 VKRenderer3D::InitSceneRenderGraph），否则附件数对不上，不能画
	std::shared_ptr<Texture2D> gEntityId;
	if (_hasEntityId)
	{
		gEntityId = ctx.GetOutput(6);
		if (!gEntityId || gEntityId->IsEmpty())
		{
			std::cout << "[ GeometryPass ] 管线带实体 ID 附件，但渲染图没有给 gEntityId 输出，跳过本帧\n";
			return;
		}
	}

	auto cmd = cmdCtx.GetCmd();

	gPosition->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
	gNormal->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
	gDepthStencil->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
	gAlbedoOpacity->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
	gMetallicRoughness->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
	gMotionVector->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
	gEmission->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
	if (gEntityId)
		gEntityId->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
	if (cmd->IsRecording())
		cmd->SubmitToQueue();

	DynamicRenderInfo renderInfo = GenerateDynamicRenderInfo(
		state,
		gPosition, gNormal, gAlbedoOpacity, gMetallicRoughness, gMotionVector, gEmission, gDepthStencil, gEntityId
	);
	DynamicViewport viewPort(state.framebuffer.width, state.framebuffer.height);

	RenderSceneGeometryPassStatic(registry, cmd, state, renderInfo, viewPort);

	// 编辑器：透明物体也写进实体 ID 缓冲（透明物体不画时不写，和画面一致）
	if (gEntityId && state.option.flags.drawTransparent)
		RenderTransparentEntityIds(registry, cmd, state, gEntityId, gDepthStencil, ctx.GetTemp(0));

	if (cmd->IsRecording())
		cmd->SubmitToQueue();
}

void GeometryPass::RenderTransparentEntityIds(RenderGraph::FrameDataRegistry& registry, const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderState& state,
	const std::shared_ptr<Texture2D>& gEntityId, const std::shared_ptr<Texture2D>& gDepthStencil, const std::shared_ptr<Texture2D>& tempDepth)
{
	if (!cmd || !gEntityId || !gDepthStencil || !tempDepth || tempDepth->IsEmpty()
		|| tempDepth->GetWidth() != gDepthStencil->GetWidth() || tempDepth->GetHeight() != gDepthStencil->GetHeight())
		return;

	// 不透明深度拷一份：透明物体在拷贝上做深度测试并写入（只留最近的透明面），gDepthStencil 保持
	// 不透明深度给后面的 Pass 用。两条模式路径（Sorted/OIT）共用这份深度拷贝和布局转换
	if (!Texture2D::CopyTextureAsync(cmd, gDepthStencil, tempDepth))
		return;
	tempDepth->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
	gDepthStencil->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
	gEntityId->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);

	if (state.option.transparentParams.mode == Scene3DRenderOption::TransparentMode::OIT)
		RenderTransparentEntityIdsOit(registry, cmd, state, gEntityId, tempDepth);
	else
		RenderTransparentEntityIdsSorted(registry, cmd, state, gEntityId, tempDepth);
}

void GeometryPass::RenderTransparentEntityIdsSorted(RenderGraph::FrameDataRegistry& registry, const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderState& state,
	const std::shared_ptr<Texture2D>& gEntityId, const std::shared_ptr<Texture2D>& tempDepth)
{
	auto indirectManager = IndirectDrawManager::Instance();
	auto materialSSBO = indirectManager->GetMaterialSSBO();
	if (!materialSSBO)
		return;

	// ── 静态透明网格：和 TransparentPass::PrepareStaticItems 一样用剔除后的扁平列表（有深度写入，
	// 顺序无所谓，不需要像绘制那样严格按深度排序）；记录每个物体的 GetTwoSided()，逐物体设置 cull mode ──
	std::vector<GeometryRenderData> staticData;
	std::vector<IndirectDrawCommand> staticCommands;
	std::vector<bool> staticTwoSided;
	const bool staticReady = _transparentIdStaticShader && _transparentIdStaticShader->IsValid();
	if (staticReady)
	{
		const auto& scene = state.objects.sceneStaticRenderData;
		using SharedLockType = IndirectDrawManager::SharedLockType;
		indirectManager->WithSharedLock({ SharedLockType::Mesh, SharedLockType::Material }, [&]()
			{
				auto appendStaticItem = [&](const VKRenderObjectData::SceneStaticRenderData::StaticMeshItem& item, const glm::mat4& model, const glm::mat4& prevModel)
				{
					if (item.entityId == UINT32_MAX || !item.meshinfo.mesh || !item.meshinfo.material)
						return;

					IndirectDrawMeta meta;
					if (!indirectManager->GetIndirectDrawMeta_LockFree(*item.DrawMesh(), meta))
						return;

					GeometryRenderData data;
					data.curTransform = model;
					data.prevTransform = prevModel;
					data.entityId = item.entityId;
					uint64_t materialIndex = 0;
					if (indirectManager->GetMaterialIndex_LockFree(*item.meshinfo.material, materialIndex))
						data.materialIndex = uint32_t(materialIndex);

					IndirectDrawCommand command{};
					command.indexCount = meta.indexCount;
					command.firstIndex = meta.firstIndex;
					command.vertexOffset = meta.vertexOffset;
					command.instanceCount = 1;
					command.firstInstance = uint32_t(staticData.size());

					staticTwoSided.push_back(item.meshinfo.material->GetTwoSided());
					staticData.push_back(data);
					staticCommands.push_back(command);
				};

				for (const auto& ref : scene.sortedTransparentCullItems)
				{
					const auto& items = ref.twoSide ? scene.transparentTwoSideItems : scene.transparentOneSideItems;
					if (ref.index >= items.size())
						continue;
					const auto& item = items[ref.index];
					appendStaticItem(item, item.transform, item.prevTransform);
				}

				// First-person overlay static transparent: no HZB, add all with firstPersonTransform
				const glm::mat4& fpTransform = state.camera.firstPersonTransform;
				for (const auto& item : scene.transparentOneSideFPItems)
					appendStaticItem(item, fpTransform * item.transform, fpTransform * item.prevTransform);
				for (const auto& item : scene.transparentTwoSideFPItems)
					appendStaticItem(item, fpTransform * item.transform, fpTransform * item.prevTransform);
			});
	}

	// ── 蒙皮透明网格：按正反面分两组（和不透明蒙皮一样），各自一次 drawIndexedIndirect + 对应 cull mode。
	// 这里不要求绘制顺序（深度测试已经保证"只留最近的透明面"），不需要像 TransparentPass::ExecuteSorted
	// 那样和 static 合并做全局深度排序 ──
	auto& indirect = state.indirectCommands;
	const auto& skinnedOneSideCommands = indirect.transparentMesh_SkinnedOneSideCommand;
	const auto& skinnedTwoSideCommands = indirect.transparentMesh_SkinnedTwoSideCommand;
	const auto& skinnedOneSideFPCommands = indirect.transparentMesh_SkinnedOneSideFPCommand;
	const auto& skinnedTwoSideFPCommands = indirect.transparentMesh_SkinnedTwoSideFPCommand;
	const auto& skinnedVertices = state.curFrameSkinnedData ? state.curFrameSkinnedData->skinnedMesh_VertexBuffer : nullptr;
	const bool drawSkinned = (!skinnedOneSideCommands.empty() || !skinnedTwoSideCommands.empty()
		|| !skinnedOneSideFPCommands.empty() || !skinnedTwoSideFPCommands.empty()) && skinnedVertices && skinnedVertices->buffer
		&& indirect.ssbo_SkinnedMesh_GeometryRenderData && indirect.ssbo_SkinnedMesh_MotionData
		&& _transparentIdSkinnedShader && _transparentIdSkinnedShader->IsValid();
	const bool drawStatic = !staticCommands.empty();
	if (!drawStatic && !drawSkinned)
		return;

	std::shared_ptr<StorageBlock> staticDataBlock;
	if (drawStatic)
	{
		staticDataBlock = registry.GetStorageBlock("geometry_transparentId_renderData");
		staticDataBlock->WriteDataAsync(cmd, staticData.data(), staticData.size() * sizeof(GeometryRenderData));
		staticDataBlock->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::StorageRead);
	}
	std::shared_ptr<IndirectBufferBlock> skinnedOneSideCommandBlock;
	std::shared_ptr<IndirectBufferBlock> skinnedTwoSideCommandBlock;
	std::shared_ptr<IndirectBufferBlock> skinnedOneSideFPCommandBlock;
	std::shared_ptr<IndirectBufferBlock> skinnedTwoSideFPCommandBlock;
	if (drawSkinned)
	{
		if (!skinnedOneSideCommands.empty())
		{
			skinnedOneSideCommandBlock = registry.GetIndirectBlock("geometry_transparentId_skinnedOneSideCommands");
			skinnedOneSideCommandBlock->WriteDataAsync(cmd, skinnedOneSideCommands.data(), skinnedOneSideCommands.size() * sizeof(IndirectDrawCommand));
			skinnedOneSideCommandBlock->Barrier(cmd, BufferUsage::TransferWrite);
		}
		if (!skinnedTwoSideCommands.empty())
		{
			skinnedTwoSideCommandBlock = registry.GetIndirectBlock("geometry_transparentId_skinnedTwoSideCommands");
			skinnedTwoSideCommandBlock->WriteDataAsync(cmd, skinnedTwoSideCommands.data(), skinnedTwoSideCommands.size() * sizeof(IndirectDrawCommand));
			skinnedTwoSideCommandBlock->Barrier(cmd, BufferUsage::TransferWrite);
		}
		if (!skinnedOneSideFPCommands.empty())
		{
			skinnedOneSideFPCommandBlock = registry.GetIndirectBlock("geometry_transparentId_skinnedOneSideFPCommands");
			skinnedOneSideFPCommandBlock->WriteDataAsync(cmd, skinnedOneSideFPCommands.data(), skinnedOneSideFPCommands.size() * sizeof(IndirectDrawCommand));
			skinnedOneSideFPCommandBlock->Barrier(cmd, BufferUsage::TransferWrite);
		}
		if (!skinnedTwoSideFPCommands.empty())
		{
			skinnedTwoSideFPCommandBlock = registry.GetIndirectBlock("geometry_transparentId_skinnedTwoSideFPCommands");
			skinnedTwoSideFPCommandBlock->WriteDataAsync(cmd, skinnedTwoSideFPCommands.data(), skinnedTwoSideFPCommands.size() * sizeof(IndirectDrawCommand));
			skinnedTwoSideFPCommandBlock->Barrier(cmd, BufferUsage::TransferWrite);
		}
	}

	DynamicRenderInfo info;
	info.SetRenderArea(state.framebuffer.width, state.framebuffer.height)
		.AddColorAttachment(gEntityId->GetImageView(vk::ImageAspectFlagBits::eColor), vk::AttachmentLoadOp::eLoad)
		.AddDepthStencilAttachment(tempDepth->GetImageView(vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil), vk::AttachmentLoadOp::eLoad);
	DynamicViewport viewport(state.framebuffer.width, state.framebuffer.height);

	cmd->setDynamicViewport(viewport);
	cmd->beginRendering(info);

	if (drawStatic)
	{
		// 逐物体单独 drawIndexed（放弃 indirect 批量绘制）：每个物体画之前按它的材质 GetTwoSided()
		// 单独设置 cull mode，twoSide 语义保留；这些物体本来就不严格按深度排序（深度写入+测试已经
		// 保证"只留最近的透明面"，绘制顺序对结果没影响，所以放弃批量不会引入新的正确性问题）
		GraphicsBindingRecord binding;
		binding.SetBindlessMaterialTexture(materialSSBO, BindlessTextureManager::Instance());
		binding.SetCameraUnifromData(state.camera.curUBO, state.camera.prevUBO);
		binding.SetStorageBlock(staticDataBlock, 2);
		_transparentIdStaticShader->Bind(cmd, binding);
		cmd->bindVertexBuffers(indirectManager->GetVertexBlock());
		cmd->bindIndexBuffer(indirectManager->GetIndexBlock());
		for (size_t i = 0; i < staticCommands.size(); i++)
		{
			cmd->setCullMode(staticTwoSided[i] ? vk::CullModeFlagBits::eNone : vk::CullModeFlagBits::eBack);
			const IndirectDrawCommand& command = staticCommands[i];
			if (command.instanceCount == 0)
				continue;
			cmd->drawIndexed(command.indexCount, command.instanceCount, command.firstIndex, command.vertexOffset, command.firstInstance);
		}
	}

	if (drawSkinned)
	{
		std::shared_ptr<StorageBlock> prevSkinnedVertices;
		if (state.preFrameSkinnedData && state.preFrameSkinnedData->skinnedMesh_VertexBuffer
			&& state.preFrameSkinnedData->skinnedMesh_VertexBuffer->buffer)
			prevSkinnedVertices = state.preFrameSkinnedData->skinnedMesh_VertexBuffer->buffer;
		else
		{
			if (!_dummySkinnedVertexBuffer)
				_dummySkinnedVertexBuffer = std::make_shared<VertexBufferBlock>(sizeof(Vertex));
			prevSkinnedVertices = _dummySkinnedVertexBuffer;
		}

		GraphicsBindingRecord binding;
		binding.SetBindlessMaterialTexture(materialSSBO, BindlessTextureManager::Instance());
		binding.SetCameraUnifromData(state.camera.curUBO, state.camera.prevUBO);
		binding.SetStorageBlock(indirect.ssbo_SkinnedMesh_GeometryRenderData, 2);
		binding.SetStorageBlock(indirect.ssbo_SkinnedMesh_MotionData, 3);
		binding.SetStorageBlock(prevSkinnedVertices, 4);
		_transparentIdSkinnedShader->Bind(cmd, binding);
		cmd->bindVertexBuffers(skinnedVertices->buffer);
		cmd->bindIndexBuffer(indirectManager->GetIndexBlock());
		if (!skinnedOneSideCommands.empty())
		{
			cmd->setCullMode(vk::CullModeFlagBits::eBack);
			cmd->drawIndexedIndirect(skinnedOneSideCommandBlock, uint32_t(skinnedOneSideCommands.size()));
		}
		if (!skinnedTwoSideCommands.empty())
		{
			cmd->setCullMode(vk::CullModeFlagBits::eNone);
			cmd->drawIndexedIndirect(skinnedTwoSideCommandBlock, uint32_t(skinnedTwoSideCommands.size()));
		}
		if (!skinnedOneSideFPCommands.empty())
		{
			cmd->setCullMode(vk::CullModeFlagBits::eBack);
			cmd->drawIndexedIndirect(skinnedOneSideFPCommandBlock, uint32_t(skinnedOneSideFPCommands.size()));
		}
		if (!skinnedTwoSideFPCommands.empty())
		{
			cmd->setCullMode(vk::CullModeFlagBits::eNone);
			cmd->drawIndexedIndirect(skinnedTwoSideFPCommandBlock, uint32_t(skinnedTwoSideFPCommands.size()));
		}
	}

	cmd->endRendering();
}

void GeometryPass::RenderTransparentEntityIdsOit(RenderGraph::FrameDataRegistry& registry, const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderState& state,
	const std::shared_ptr<Texture2D>& gEntityId, const std::shared_ptr<Texture2D>& tempDepth)
{
	auto indirectManager = IndirectDrawManager::Instance();
	auto materialSSBO = indirectManager->GetMaterialSSBO();
	if (!materialSSBO)
		return;

	auto& indirect = state.indirectCommands;
	const size_t oneSideCount = indirect.transparentMesh_OneSideCommand.size();
	const size_t twoSideCount = indirect.transparentMesh_TwoSideCommand.size();
	const bool staticReady = _transparentIdStaticShader && _transparentIdStaticShader->IsValid()
		&& indirect.ssbo_TransparentMesh_GeometryRenderData && (oneSideCount > 0 || twoSideCount > 0);

	const size_t fpOneSideCount = indirect.transparentMesh_OneSideFPCommand.size();
	const size_t fpTwoSideCount = indirect.transparentMesh_TwoSideFPCommand.size();
	const bool staticFPReady = _transparentIdStaticShader && _transparentIdStaticShader->IsValid()
		&& indirect.ssbo_TransparentMeshFP_GeometryRenderData && (fpOneSideCount > 0 || fpTwoSideCount > 0);

	// ── 蒙皮透明网格：和 Sorted 路径一样按正反面分两组，SkinnedPass 已经生成命令和 GeometryRenderData ──
	const auto& skinnedOneSideCommands = indirect.transparentMesh_SkinnedOneSideCommand;
	const auto& skinnedTwoSideCommands = indirect.transparentMesh_SkinnedTwoSideCommand;
	const auto& skinnedOneSideFPCommands = indirect.transparentMesh_SkinnedOneSideFPCommand;
	const auto& skinnedTwoSideFPCommands = indirect.transparentMesh_SkinnedTwoSideFPCommand;
	const auto& skinnedVertices = state.curFrameSkinnedData ? state.curFrameSkinnedData->skinnedMesh_VertexBuffer : nullptr;
	const bool drawSkinned = (!skinnedOneSideCommands.empty() || !skinnedTwoSideCommands.empty()
		|| !skinnedOneSideFPCommands.empty() || !skinnedTwoSideFPCommands.empty()) && skinnedVertices && skinnedVertices->buffer
		&& indirect.ssbo_SkinnedMesh_GeometryRenderData && indirect.ssbo_SkinnedMesh_MotionData
		&& _transparentIdSkinnedShader && _transparentIdSkinnedShader->IsValid();

	if (!staticReady && !staticFPReady && !drawSkinned)
		return;

	std::shared_ptr<IndirectBufferBlock> skinnedOneSideCommandBlock;
	std::shared_ptr<IndirectBufferBlock> skinnedTwoSideCommandBlock;
	std::shared_ptr<IndirectBufferBlock> skinnedOneSideFPCommandBlock;
	std::shared_ptr<IndirectBufferBlock> skinnedTwoSideFPCommandBlock;
	std::shared_ptr<IndirectBufferBlock> fpOneSideCommandBlock;
	std::shared_ptr<IndirectBufferBlock> fpTwoSideCommandBlock;
	if (staticFPReady)
	{
		if (fpOneSideCount > 0)
		{
			fpOneSideCommandBlock = registry.GetIndirectBlock("geometry_transparentId_fpOneSideCommands");
			fpOneSideCommandBlock->WriteDataAsync(cmd, indirect.transparentMesh_OneSideFPCommand.data(), fpOneSideCount * sizeof(IndirectDrawCommand));
			fpOneSideCommandBlock->Barrier(cmd, BufferUsage::TransferWrite);
		}
		if (fpTwoSideCount > 0)
		{
			fpTwoSideCommandBlock = registry.GetIndirectBlock("geometry_transparentId_fpTwoSideCommands");
			fpTwoSideCommandBlock->WriteDataAsync(cmd, indirect.transparentMesh_TwoSideFPCommand.data(), fpTwoSideCount * sizeof(IndirectDrawCommand));
			fpTwoSideCommandBlock->Barrier(cmd, BufferUsage::TransferWrite);
		}
	}
	if (drawSkinned)
	{
		if (!skinnedOneSideCommands.empty())
		{
			skinnedOneSideCommandBlock = registry.GetIndirectBlock("geometry_transparentId_skinnedOneSideCommands");
			skinnedOneSideCommandBlock->WriteDataAsync(cmd, skinnedOneSideCommands.data(), skinnedOneSideCommands.size() * sizeof(IndirectDrawCommand));
			skinnedOneSideCommandBlock->Barrier(cmd, BufferUsage::TransferWrite);
		}
		if (!skinnedTwoSideCommands.empty())
		{
			skinnedTwoSideCommandBlock = registry.GetIndirectBlock("geometry_transparentId_skinnedTwoSideCommands");
			skinnedTwoSideCommandBlock->WriteDataAsync(cmd, skinnedTwoSideCommands.data(), skinnedTwoSideCommands.size() * sizeof(IndirectDrawCommand));
			skinnedTwoSideCommandBlock->Barrier(cmd, BufferUsage::TransferWrite);
		}
		if (!skinnedOneSideFPCommands.empty())
		{
			skinnedOneSideFPCommandBlock = registry.GetIndirectBlock("geometry_transparentId_skinnedOneSideFPCommands");
			skinnedOneSideFPCommandBlock->WriteDataAsync(cmd, skinnedOneSideFPCommands.data(), skinnedOneSideFPCommands.size() * sizeof(IndirectDrawCommand));
			skinnedOneSideFPCommandBlock->Barrier(cmd, BufferUsage::TransferWrite);
		}
		if (!skinnedTwoSideFPCommands.empty())
		{
			skinnedTwoSideFPCommandBlock = registry.GetIndirectBlock("geometry_transparentId_skinnedTwoSideFPCommands");
			skinnedTwoSideFPCommandBlock->WriteDataAsync(cmd, skinnedTwoSideFPCommands.data(), skinnedTwoSideFPCommands.size() * sizeof(IndirectDrawCommand));
			skinnedTwoSideFPCommandBlock->Barrier(cmd, BufferUsage::TransferWrite);
		}
	}

	DynamicRenderInfo info;
	info.SetRenderArea(state.framebuffer.width, state.framebuffer.height)
		.AddColorAttachment(gEntityId->GetImageView(vk::ImageAspectFlagBits::eColor), vk::AttachmentLoadOp::eLoad)
		.AddDepthStencilAttachment(tempDepth->GetImageView(vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil), vk::AttachmentLoadOp::eLoad);
	DynamicViewport viewport(state.framebuffer.width, state.framebuffer.height);

	cmd->setDynamicViewport(viewport);
	cmd->beginRendering(info);

	if (staticReady)
	{
		// 和 GeometryPass::RenderSceneGeometryPassStatic 对不透明物体的消费方式完全对齐：直接绑
		// PreCalculatePass 产出的全局 GeometryRenderData，oneSide/twoSide 各一次 drawIndexedIndirectCount，
		// 压缩命令/计数由 HZBPass::GetOitTransparentOcclusionCulling 当帧产出，全程无 CPU 回读
		GraphicsBindingRecord binding;
		binding.SetBindlessMaterialTexture(materialSSBO, BindlessTextureManager::Instance());
		binding.SetCameraUnifromData(state.camera.curUBO, state.camera.prevUBO);
		binding.SetStorageBlock(indirect.ssbo_TransparentMesh_GeometryRenderData, 2);
		_transparentIdStaticShader->Bind(cmd, binding);
		cmd->bindVertexBuffers(indirectManager->GetVertexBlock());
		cmd->bindIndexBuffer(indirectManager->GetIndexBlock());

		if (oneSideCount > 0 && indirect.ssbo_TransparentMesh_OneSideCompactedCommand && indirect.ssbo_TransparentMesh_OneSideDrawCount)
		{
			cmd->setCullMode(vk::CullModeFlagBits::eBack);
			cmd->drawIndexedIndirectCount(indirect.ssbo_TransparentMesh_OneSideCompactedCommand, indirect.ssbo_TransparentMesh_OneSideDrawCount, uint32_t(oneSideCount));
		}
		if (twoSideCount > 0 && indirect.ssbo_TransparentMesh_TwoSideCompactedCommand && indirect.ssbo_TransparentMesh_TwoSideDrawCount)
		{
			cmd->setCullMode(vk::CullModeFlagBits::eNone);
			cmd->drawIndexedIndirectCount(indirect.ssbo_TransparentMesh_TwoSideCompactedCommand, indirect.ssbo_TransparentMesh_TwoSideDrawCount, uint32_t(twoSideCount));
		}
	}

	if (staticFPReady)
	{
		GraphicsBindingRecord binding;
		binding.SetBindlessMaterialTexture(materialSSBO, BindlessTextureManager::Instance());
		binding.SetCameraUnifromData(state.camera.curUBO, state.camera.prevUBO);
		binding.SetStorageBlock(indirect.ssbo_TransparentMeshFP_GeometryRenderData, 2);
		_transparentIdStaticShader->Bind(cmd, binding);
		cmd->bindVertexBuffers(indirectManager->GetVertexBlock());
		cmd->bindIndexBuffer(indirectManager->GetIndexBlock());

		if (fpOneSideCount > 0)
		{
			fpOneSideCommandBlock->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::IndirectRead);
			cmd->setCullMode(vk::CullModeFlagBits::eBack);
			cmd->drawIndexedIndirect(fpOneSideCommandBlock, uint32_t(fpOneSideCount));
		}
		if (fpTwoSideCount > 0)
		{
			fpTwoSideCommandBlock->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::IndirectRead);
			cmd->setCullMode(vk::CullModeFlagBits::eNone);
			cmd->drawIndexedIndirect(fpTwoSideCommandBlock, uint32_t(fpTwoSideCount));
		}
	}

	if (drawSkinned)
	{
		std::shared_ptr<StorageBlock> prevSkinnedVertices;
		if (state.preFrameSkinnedData && state.preFrameSkinnedData->skinnedMesh_VertexBuffer
			&& state.preFrameSkinnedData->skinnedMesh_VertexBuffer->buffer)
			prevSkinnedVertices = state.preFrameSkinnedData->skinnedMesh_VertexBuffer->buffer;
		else
		{
			if (!_dummySkinnedVertexBuffer)
				_dummySkinnedVertexBuffer = std::make_shared<VertexBufferBlock>(sizeof(Vertex));
			prevSkinnedVertices = _dummySkinnedVertexBuffer;
		}

		GraphicsBindingRecord binding;
		binding.SetBindlessMaterialTexture(materialSSBO, BindlessTextureManager::Instance());
		binding.SetCameraUnifromData(state.camera.curUBO, state.camera.prevUBO);
		binding.SetStorageBlock(indirect.ssbo_SkinnedMesh_GeometryRenderData, 2);
		binding.SetStorageBlock(indirect.ssbo_SkinnedMesh_MotionData, 3);
		binding.SetStorageBlock(prevSkinnedVertices, 4);
		_transparentIdSkinnedShader->Bind(cmd, binding);
		cmd->bindVertexBuffers(skinnedVertices->buffer);
		cmd->bindIndexBuffer(indirectManager->GetIndexBlock());
		if (!skinnedOneSideCommands.empty())
		{
			cmd->setCullMode(vk::CullModeFlagBits::eBack);
			cmd->drawIndexedIndirect(skinnedOneSideCommandBlock, uint32_t(skinnedOneSideCommands.size()));
		}
		if (!skinnedTwoSideCommands.empty())
		{
			cmd->setCullMode(vk::CullModeFlagBits::eNone);
			cmd->drawIndexedIndirect(skinnedTwoSideCommandBlock, uint32_t(skinnedTwoSideCommands.size()));
		}
		if (!skinnedOneSideFPCommands.empty())
		{
			cmd->setCullMode(vk::CullModeFlagBits::eBack);
			cmd->drawIndexedIndirect(skinnedOneSideFPCommandBlock, uint32_t(skinnedOneSideFPCommands.size()));
		}
		if (!skinnedTwoSideFPCommands.empty())
		{
			cmd->setCullMode(vk::CullModeFlagBits::eNone);
			cmd->drawIndexedIndirect(skinnedTwoSideFPCommandBlock, uint32_t(skinnedTwoSideFPCommands.size()));
		}
	}

	cmd->endRendering();
}

void GeometryPass::FrameEnd(RenderGraph::FrameDataRegistry& registry, RenderState& state)
{}

void GeometryPass::RenderSceneGeometryPassStatic(RenderGraph::FrameDataRegistry& registry, const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderState& state, DynamicRenderInfo& renderInfo, DynamicViewport& viewPort)
{
	auto& indirectCommands = state.indirectCommands;
	// 不透明 GPU 压缩绘制：hasStaticMeshes 现在看的是全局（未剔除）的命令总数，具体哪些可见
	// 由 HZBPass::GetOpaqueOcclusionCulling 的 compute shader 当帧决定，这里不再关心
	const size_t oneSideCommandCount = indirectCommands.staticMesh_OneSideCommand.size();
	const size_t twoSideCommandCount = indirectCommands.staticMesh_TwoSideCommand.size();
	bool hasStaticMeshes = (oneSideCommandCount > 0 || twoSideCommandCount > 0)
		&& indirectCommands.ssbo_StaticMesh_GeometryRenderData;

	// First-person overlay: same full-command draw, no HZB compaction
	const size_t fpOneSideCommandCount = indirectCommands.staticMesh_OneSideFPCommand.size();
	const size_t fpTwoSideCommandCount = indirectCommands.staticMesh_TwoSideFPCommand.size();
	bool hasStaticFP = (fpOneSideCommandCount > 0 || fpTwoSideCommandCount > 0)
		&& indirectCommands.ssbo_StaticMeshFP_GeometryRenderData;
	bool hasSkinnedMeshes = !indirectCommands.skinnedMesh_OneSideCommand.empty() || !indirectCommands.skinnedMesh_TwoSideCommand.empty()
		|| !indirectCommands.skinnedMesh_OneSideFPCommand.empty() || !indirectCommands.skinnedMesh_TwoSideFPCommand.empty();

	// 没有可绘制的网格时也要走一遍 beginRendering：GBuffer / 深度只靠 loadOp = eClear 清空，
	// 直接返回的话它们保留上一帧（或纹理池里别的资源）的内容，光照 / SSAO / 天空 / 间接光都会读到残影
	auto clearOnly = [&]() {
		cmd->setDynamicViewport(viewPort);
		cmd->beginRendering(renderInfo);
		cmd->endRendering();
		};

	if (!hasStaticMeshes && !hasStaticFP && (!hasSkinnedMeshes
		|| !state.curFrameSkinnedData
		|| !state.curFrameSkinnedData->skinnedMesh_VertexBuffer
		|| !state.curFrameSkinnedData->skinnedMesh_VertexBuffer->buffer))
	{
		clearOnly();
		return;
	}

	auto& shader = _staticShader;
	GraphicsBindingRecord binding;
	// 不透明 GPU 压缩绘制：直接绑全局 renderdata（PreCalculatePass 已上传，下标和压缩命令的
	// firstInstance 天然对齐），不再需要每帧 CPU 重建一份紧凑数组
	if (hasStaticMeshes)
	{
		binding.SetStorageBlock(indirectCommands.ssbo_StaticMesh_GeometryRenderData, 2);
		binding.SetBindlessMaterialTexture(IndirectDrawManager::Instance()->GetMaterialSSBO(), BindlessTextureManager::Instance());
	}

	binding.SetCameraUnifromData(state.camera.curUBO, state.camera.prevUBO);

	auto skinnedOneSideCommandBuffer = registry.GetIndirectBlock("skinnedOneSideGeometryCommandBuffer");
	auto skinnedTwoSideCommandBuffer = registry.GetIndirectBlock("skinnedTwoSideGeometryCommandBuffer");
	auto skinnedOneSideFPCommandBuffer = registry.GetIndirectBlock("skinnedOneSideFPGeometryCommandBuffer");
	auto skinnedTwoSideFPCommandBuffer = registry.GetIndirectBlock("skinnedTwoSideFPGeometryCommandBuffer");
	auto fpOneSideCommandBuffer = registry.GetIndirectBlock("fpOneSideGeometryCommandBuffer");
	auto fpTwoSideCommandBuffer = registry.GetIndirectBlock("fpTwoSideGeometryCommandBuffer");
	if (hasStaticFP)
	{
		if (!indirectCommands.staticMesh_OneSideFPCommand.empty())
			fpOneSideCommandBuffer->WriteDataAsync(cmd, indirectCommands.staticMesh_OneSideFPCommand.data(), indirectCommands.staticMesh_OneSideFPCommand.size() * sizeof(IndirectDrawCommand));
		if (!indirectCommands.staticMesh_TwoSideFPCommand.empty())
			fpTwoSideCommandBuffer->WriteDataAsync(cmd, indirectCommands.staticMesh_TwoSideFPCommand.data(), indirectCommands.staticMesh_TwoSideFPCommand.size() * sizeof(IndirectDrawCommand));
	}
	if (hasSkinnedMeshes)
	{
		if (!indirectCommands.skinnedMesh_OneSideCommand.empty())
			skinnedOneSideCommandBuffer->WriteDataAsync(cmd, indirectCommands.skinnedMesh_OneSideCommand.data(), indirectCommands.skinnedMesh_OneSideCommand.size() * sizeof(IndirectDrawCommand));
		if (!indirectCommands.skinnedMesh_TwoSideCommand.empty())
			skinnedTwoSideCommandBuffer->WriteDataAsync(cmd, indirectCommands.skinnedMesh_TwoSideCommand.data(), indirectCommands.skinnedMesh_TwoSideCommand.size() * sizeof(IndirectDrawCommand));
		if (!indirectCommands.skinnedMesh_OneSideFPCommand.empty())
			skinnedOneSideFPCommandBuffer->WriteDataAsync(cmd, indirectCommands.skinnedMesh_OneSideFPCommand.data(), indirectCommands.skinnedMesh_OneSideFPCommand.size() * sizeof(IndirectDrawCommand));
		if (!indirectCommands.skinnedMesh_TwoSideFPCommand.empty())
			skinnedTwoSideFPCommandBuffer->WriteDataAsync(cmd, indirectCommands.skinnedMesh_TwoSideFPCommand.data(), indirectCommands.skinnedMesh_TwoSideFPCommand.size() * sizeof(IndirectDrawCommand));
	}

	cmd->setDynamicViewport(viewPort);
	cmd->beginRendering(renderInfo);

	auto indirectManager = IndirectDrawManager::Instance();

	shader->Bind(cmd, binding);
	if (oneSideCommandCount > 0 && indirectCommands.ssbo_StaticMesh_OneSideCompactedCommand && indirectCommands.ssbo_StaticMesh_OneSideDrawCount)
	{
		cmd->setCullMode(vk::CullModeFlagBits::eBack);
		cmd->bindVertexBuffers(indirectManager->GetVertexBlock());
		cmd->bindIndexBuffer(indirectManager->GetIndexBlock());
		cmd->drawIndexedIndirectCount(indirectCommands.ssbo_StaticMesh_OneSideCompactedCommand, indirectCommands.ssbo_StaticMesh_OneSideDrawCount, uint32_t(oneSideCommandCount));
	}

	if (twoSideCommandCount > 0 && indirectCommands.ssbo_StaticMesh_TwoSideCompactedCommand && indirectCommands.ssbo_StaticMesh_TwoSideDrawCount)
	{
		cmd->setCullMode(vk::CullModeFlagBits::eNone);
		cmd->bindVertexBuffers(indirectManager->GetVertexBlock());
		cmd->bindIndexBuffer(indirectManager->GetIndexBlock());
		cmd->drawIndexedIndirectCount(indirectCommands.ssbo_StaticMesh_TwoSideCompactedCommand, indirectCommands.ssbo_StaticMesh_TwoSideDrawCount, uint32_t(twoSideCommandCount));
	}

	// 第一人称叠加层静态不透明：全量命令直接 drawIndexedIndirect，绑独立 GeometryRenderData（模型已乘 firstPersonTransform）
	if (hasStaticFP)
	{
		GraphicsBindingRecord fpBinding;
		fpBinding.SetStorageBlock(indirectCommands.ssbo_StaticMeshFP_GeometryRenderData, 2);
		fpBinding.SetBindlessMaterialTexture(indirectManager->GetMaterialSSBO(), BindlessTextureManager::Instance());
		fpBinding.SetCameraUnifromData(state.camera.curUBO, state.camera.prevUBO);
		shader->Bind(cmd, fpBinding);

		if (fpOneSideCommandCount > 0)
		{
			fpOneSideCommandBuffer->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::IndirectRead);
			cmd->setCullMode(vk::CullModeFlagBits::eBack);
			cmd->bindVertexBuffers(indirectManager->GetVertexBlock());
			cmd->bindIndexBuffer(indirectManager->GetIndexBlock());
			cmd->drawIndexedIndirect(fpOneSideCommandBuffer, fpOneSideCommandCount);
		}
		if (fpTwoSideCommandCount > 0)
		{
			fpTwoSideCommandBuffer->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::IndirectRead);
			cmd->setCullMode(vk::CullModeFlagBits::eNone);
			cmd->bindVertexBuffers(indirectManager->GetVertexBlock());
			cmd->bindIndexBuffer(indirectManager->GetIndexBlock());
			cmd->drawIndexedIndirect(fpTwoSideCommandBuffer, fpTwoSideCommandCount);
		}
	}

	if (hasSkinnedMeshes)
	{
		auto& curSkinnedVertices = state.curFrameSkinnedData->skinnedMesh_VertexBuffer;

		std::shared_ptr<StorageBlock> prevSkinnedVertices;
		if (state.preFrameSkinnedData
			&& state.preFrameSkinnedData->skinnedMesh_VertexBuffer
			&& state.preFrameSkinnedData->skinnedMesh_VertexBuffer->buffer)
			prevSkinnedVertices = state.preFrameSkinnedData->skinnedMesh_VertexBuffer->buffer;
		else
		{
			if (!_dummySkinnedVertexBuffer)
				_dummySkinnedVertexBuffer = std::make_shared<VertexBufferBlock>(sizeof(Vertex));
			prevSkinnedVertices = _dummySkinnedVertexBuffer;
		}

		GraphicsBindingRecord skinnedBinding;
		skinnedBinding.SetStorageBlock(indirectCommands.ssbo_SkinnedMesh_GeometryRenderData, 2);
		skinnedBinding.SetStorageBlock(indirectCommands.ssbo_SkinnedMesh_MotionData, 3);
		skinnedBinding.SetStorageBlock(prevSkinnedVertices, 4);
		prevSkinnedVertices->Barrier(cmd, BufferUsage::VertexAttributeRead, BufferUsage::StorageRead);
		auto indirectManager = IndirectDrawManager::Instance();
		skinnedBinding.SetBindlessMaterialTexture(indirectManager->GetMaterialSSBO(), BindlessTextureManager::Instance());
		skinnedBinding.SetCameraUnifromData(state.camera.curUBO, state.camera.prevUBO);
		if (_skinnedShader->IsValid())
			_skinnedShader->Bind(cmd, skinnedBinding);
		else
			shader->Bind(cmd, skinnedBinding);

		if (!indirectCommands.skinnedMesh_OneSideCommand.empty())
		{
			skinnedOneSideCommandBuffer->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::IndirectRead);
			cmd->setCullMode(vk::CullModeFlagBits::eBack);
			cmd->bindVertexBuffers(curSkinnedVertices->buffer);
			cmd->bindIndexBuffer(indirectManager->GetIndexBlock());
			cmd->drawIndexedIndirect(skinnedOneSideCommandBuffer, indirectCommands.skinnedMesh_OneSideCommand.size());
		}

		if (!indirectCommands.skinnedMesh_TwoSideCommand.empty())
		{
			skinnedTwoSideCommandBuffer->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::IndirectRead);
			cmd->setCullMode(vk::CullModeFlagBits::eNone);
			cmd->bindVertexBuffers(curSkinnedVertices->buffer);
			cmd->bindIndexBuffer(indirectManager->GetIndexBlock());
			cmd->drawIndexedIndirect(skinnedTwoSideCommandBuffer, indirectCommands.skinnedMesh_TwoSideCommand.size());
		}

		// 第一人称叠加层蒙皮不透明（GeometryRenderData 里模型已乘 firstPersonTransform）
		if (!indirectCommands.skinnedMesh_OneSideFPCommand.empty())
		{
			skinnedOneSideFPCommandBuffer->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::IndirectRead);
			cmd->setCullMode(vk::CullModeFlagBits::eBack);
			cmd->bindVertexBuffers(curSkinnedVertices->buffer);
			cmd->bindIndexBuffer(indirectManager->GetIndexBlock());
			cmd->drawIndexedIndirect(skinnedOneSideFPCommandBuffer, indirectCommands.skinnedMesh_OneSideFPCommand.size());
		}

		if (!indirectCommands.skinnedMesh_TwoSideFPCommand.empty())
		{
			skinnedTwoSideFPCommandBuffer->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::IndirectRead);
			cmd->setCullMode(vk::CullModeFlagBits::eNone);
			cmd->bindVertexBuffers(curSkinnedVertices->buffer);
			cmd->bindIndexBuffer(indirectManager->GetIndexBlock());
			cmd->drawIndexedIndirect(skinnedTwoSideFPCommandBuffer, indirectCommands.skinnedMesh_TwoSideFPCommand.size());
		}
	}

	cmd->endRendering();
}

void GBufferHistoryCopyPass::Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state)
{
	const auto policy = GetIndirectLightingPolicy(state);
	const bool trace = policy.RunsRTGI() || policy.RunsRTR();
	const bool denoise = trace || policy.RunsSSGI() || policy.RunsSSR();
	const bool depthHistory = denoise || VolumePassFlags::FromState(state).scatterFiltered;
	const bool taa = state.option.antiAliasingMode == Scene3DRenderOption::AntiAliasingMode::TAA;
	if (!depthHistory && !taa) return;

	auto cmd = cmdCtx.GetCmd();
	if (!cmd) return;

	auto position = ctx.GetInput(0);
	auto depth = ctx.GetFrameLocal(0);
	if (denoise)
		Texture2D::CopyTextureAsync(cmd, position, ctx.GetPersitent(0));
	if (depthHistory)
		Texture2D::CopyTextureAsync(cmd, depth, ctx.GetPersitent(1));
	if (trace)
	{
		auto entityId = ctx.GetInput(2);
		auto previousId = ctx.GetPersitent(2);
		if (entityId && previousId)
			Texture2D::CopyTextureAsync(cmd, entityId, previousId);
	}

	// These belong to the flight. Postprocessing may overlap the next frame's graph.
	if (taa)
	{
		Texture2D::CopyTextureAsync(cmd, position, ctx.GetExternal(0));
		Texture2D::CopyTextureAsync(cmd, depth, ctx.GetExternal(1));
		Texture2D::CopyTextureAsync(cmd, ctx.GetInput(1), ctx.GetExternal(2));
	}

	if (cmd->IsRecording())
		cmd->SubmitToQueue();
}
