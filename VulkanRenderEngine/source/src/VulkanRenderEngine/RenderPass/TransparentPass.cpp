#include "vkstdafx.h"
#include "VulkanRenderEngine/RenderPass/TransparentPass.h"
#include "VulkanRenderEngine/General/RenderHelper.h"
#include "VulkanRenderEngine/General/AreaLightTextureManager.h"
#include "VulkanRenderEngine/General/IndirectDrawManager.h"
#include "VulkanRenderEngine/Base/Material.h"

#include <algorithm>
#include <execution>
#include <fstream>
#include <numeric>

using namespace VKRenderObjectData;

namespace
{
	// OIT 累积缓冲
	vk::PipelineColorBlendAttachmentState MakeOitAccumBlend()
	{
		vk::PipelineColorBlendAttachmentState blend;
		blend
			.setBlendEnable(true)
			.setColorBlendOp(vk::BlendOp::eAdd)
			.setAlphaBlendOp(vk::BlendOp::eAdd)
			.setSrcColorBlendFactor(vk::BlendFactor::eOne)
			.setDstColorBlendFactor(vk::BlendFactor::eOne)
			.setSrcAlphaBlendFactor(vk::BlendFactor::eOne)
			.setDstAlphaBlendFactor(vk::BlendFactor::eOne)
			.setColorWriteMask(vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG | vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA);
		return blend;
	}

	// OIT 透射率缓冲
	vk::PipelineColorBlendAttachmentState MakeOitRevealBlend()
	{
		vk::PipelineColorBlendAttachmentState blend;
		blend
			.setBlendEnable(true)
			.setColorBlendOp(vk::BlendOp::eAdd)
			.setAlphaBlendOp(vk::BlendOp::eAdd)
			.setSrcColorBlendFactor(vk::BlendFactor::eZero)
			.setDstColorBlendFactor(vk::BlendFactor::eOneMinusSrcColor)
			.setSrcAlphaBlendFactor(vk::BlendFactor::eZero)
			.setDstAlphaBlendFactor(vk::BlendFactor::eOneMinusSrcColor)
			.setColorWriteMask(vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG | vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA);
		return blend;
	}
}

TransparentPass::TransparentPass(
	const std::string& vertexShaderPath,
	const std::string& fragmentShaderPath,
	const std::string& oitVertexShaderPath,
	const std::string& oitFragmentShaderPath,
	const std::string& oitCompositeVertexShaderPath,
	const std::string& oitCompositeFragmentShaderPath
)
{
	// ---------------- Sorted：直接前向着色到场景色 ----------------
	{
		_sortedShader = std::make_shared<GraphicsPipeline>();

		GraphicsPipelineConfig config;
		config.vertexPath = vertexShaderPath;
		config.fragmentPath = fragmentShaderPath;

		config.AddVertexInputAttributeDescription(StaticMesh::GetVertexInputAttributeDescription());
		config.AddVertexInputBindingDescription(StaticMesh::GetVertexInputBindingDescription());

		config.AddColorAttachment(vk::Format::eR16G16B16A16Sfloat, GraphicsPipelineConfig::DefaultColorAttachmentTransparentBlend);

		config.SetDepthStencilAttachmentFormat(vk::Format::eD24UnormS8Uint);
		config.SetDepthTest(true, false);

		config
			.AddStorageBuffer(2)				// render data
			.AddCameraUnifromDataBinding()		// set 1
			.AddBindlessMaterialTextureBinding()// set 2
			.AddLightDataBinding()				// set 3
			.AddUnifromTexture(8);				// set 0 binding 8 = shadow atlas

		config.AddDynamicState(vk::DynamicState::eCullMode);

		if (config.Validate())
			_sortedShader->Create(config);
	}

	// OIT 累积
	{
		GraphicsPipelineConfig config;
		config.vertexPath = oitVertexShaderPath;
		config.fragmentPath = oitFragmentShaderPath;

		config.AddVertexInputAttributeDescription(StaticMesh::GetVertexInputAttributeDescription());
		config.AddVertexInputBindingDescription(StaticMesh::GetVertexInputBindingDescription());

		config.AddColorAttachment(vk::Format::eR16G16B16A16Sfloat, MakeOitAccumBlend());
		config.AddColorAttachment(vk::Format::eR16Sfloat, MakeOitRevealBlend());

		config.SetDepthStencilAttachmentFormat(vk::Format::eD24UnormS8Uint);
		config.SetDepthTest(true, false);
		// 双面材质支持：cull mode 改成动态声明，绘制前按物体的 GetTwoSided() 逐个设置
		// （和 _sortedShader 一样），不再固定烘成 eBack
		config.AddDynamicState(vk::DynamicState::eCullMode);

		config
			.AddStorageBuffer(2)
			.AddCameraUnifromDataBinding()
			.AddBindlessMaterialTextureBinding()
			.AddLightDataBinding()
			.AddUnifromTexture(8);

		_oitShader = std::make_shared<GraphicsPipeline>();
		if (config.Validate())
			_oitShader->Create(config);
	}

	// OIT 合成
	{
		GraphicsPipelineConfig config;
		config.vertexPath = oitCompositeVertexShaderPath;
		config.fragmentPath = oitCompositeFragmentShaderPath;

		config.AddColorAttachment(vk::Format::eR16G16B16A16Sfloat, GraphicsPipelineConfig::DefaultColorAttachmentTransparentBlend);
		config.SetDepthStencilAttachmentFormat(vk::Format::eD24UnormS8Uint);
		config.SetDepthTest(false, false, vk::CompareOp::eAlways);
		config.SetCullMode(vk::CullModeFlagBits::eNone);
		config.SetTopology(vk::PrimitiveTopology::eTriangleList);
		config.AddUnifromTexture(1, 0);		// accum
		config.AddUnifromTexture(2, 0);		// reveal

		_oitCompositeShader = std::make_shared<GraphicsPipeline>();
		if (config.Validate())
			_oitCompositeShader->Create(config);
	}
}

bool TransparentPass::ShouldExecute(RenderGraph::FrameDataRegistry& registry, RenderState& state)
{
	if (!state.option.flags.drawTransparent)
		return false;

	return HasDrawableItems(state);
}

bool TransparentPass::HasDrawableItems(RenderState& state) const
{
	const auto& scene = state.objects.sceneStaticRenderData;
	return !scene.transparentOneSideItems.empty()
		|| !scene.transparentTwoSideItems.empty()
		|| !scene.transparentOneSideFPItems.empty()
		|| !scene.transparentTwoSideFPItems.empty()
		|| !state.objects.sceneSkinnedRenderData.transparentOneSideItems.empty()
		|| !state.objects.sceneSkinnedRenderData.transparentTwoSideItems.empty()
		|| !state.objects.sceneSkinnedRenderData.transparentOneSideFPItems.empty()
		|| !state.objects.sceneSkinnedRenderData.transparentTwoSideFPItems.empty();
}

void TransparentPass::PrepareSortedItems(RenderState& state)
{
	auto& scene = state.objects.sceneStaticRenderData;
	auto& oneSideItems = scene.transparentOneSideItems;
	auto& twoSideItems = scene.transparentTwoSideItems;
	auto& cullItems = scene.sortedTransparentCullItems;

	_sortedEntries.clear();
	_renderData.clear();

	// 蒙皮半透明物体不参与遮挡剔除，全量都是候选（和 static 的 cullIndex 性质不同：
	// static 已经过视锥+遮挡剔除，skinned 还没有，这里直接拿 SceneSkinnedRenderData 的全量列表）
	auto& skinned = state.objects.sceneSkinnedRenderData;
	auto& skinnedOneSideItems = skinned.transparentOneSideItems;
	auto& skinnedTwoSideItems = skinned.transparentTwoSideItems;
	auto& skinnedOneSideCommands = state.indirectCommands.transparentMesh_SkinnedOneSideCommand;
	auto& skinnedTwoSideCommands = state.indirectCommands.transparentMesh_SkinnedTwoSideCommand;
	auto& skinnedFPOneSideItems = skinned.transparentOneSideFPItems;
	auto& skinnedFPTwoSideItems = skinned.transparentTwoSideFPItems;
	auto& skinnedFPOneSideCommands = state.indirectCommands.transparentMesh_SkinnedOneSideFPCommand;
	auto& skinnedFPTwoSideCommands = state.indirectCommands.transparentMesh_SkinnedTwoSideFPCommand;

	// 普通 static 依赖 HZB 剔除结果；FP static 不做剔除，全量直接进候选
	const bool hasStatic = (!oneSideItems.empty() || !twoSideItems.empty()) && !cullItems.empty();
	const bool hasStaticFP = !scene.transparentOneSideFPItems.empty() || !scene.transparentTwoSideFPItems.empty();
	const bool hasSkinned = !skinnedOneSideItems.empty() || !skinnedTwoSideItems.empty()
		|| !skinnedFPOneSideItems.empty() || !skinnedFPTwoSideItems.empty();
	if (!hasStatic && !hasStaticFP && !hasSkinned)
		return;

	const glm::mat4& view = state.camera.view;
	const glm::mat4& firstPersonTransform = state.camera.firstPersonTransform;
	const glm::mat4& prevFirstPersonTransform = state.camera.prevFirstPersonTransform;

	// 视空间 z 就是深度：view * center 之后取 -z，越大越远
	auto ViewDepthOfPoint = [&](const glm::vec3& worldPos) -> float
		{
			glm::vec3 viewCenter = glm::vec3(view * glm::vec4(worldPos, 1.0f));
			return -viewCenter.z;
		};
	// static：用 AABB 中心（StaticMesh 有 GetAABB()，精度更高）；model 已是按视图层换算后的模型矩阵
	auto ViewDepthOfStatic = [&](const VKRenderObjectData::Item& item, const std::shared_ptr<StaticMesh>& mesh, const glm::mat4& model) -> float
		{
			if (!mesh) return 0.f;
			AABB aabb = mesh->GetAABB();
			aabb.MakeTransform(model);
			glm::vec3 center = (aabb.min + aabb.max) * 0.5f;
			return ViewDepthOfPoint(center);
		};
	// skinned：SkinnedMesh 没有 GetAABB()，用 model 的平移分量估算（排序键不要求精确边界）
	auto ViewDepthOfSkinned = [&](const VKRenderObjectData::Item& item, bool firstPerson) -> float
		{
			const glm::mat4 model = firstPerson ? firstPersonTransform * item.transform : item.transform;
			return ViewDepthOfPoint(glm::vec3(model[3]));
		};

	// 统一的候选条目：static 用紧凑重编号（本函数结尾重新生成 firstInstance），skinned 直接
	// 复用 SkinnedPass 已经产出的 command（firstInstance 已经是全局 GeometryRenderData 下标，
	// 不需要也不能重新编号——见 gl_BaseInstance 查表机制）
	struct Candidate { float depth; SortedEntry entry; };
	std::vector<Candidate> candidates;

	// ── static 候选：和原来一样先收集按 cullItems 筛过的物体，但这里先不建紧凑命令，
	// 等合并排序完成后再统一重新编号（static 的 firstInstance 依赖它在 _renderData 里的最终位置）──
	// staticMeshIndices 并行于 candidates 里 isSkinned==false 的部分，记录候选来自哪个列表的哪一项
	std::vector<VKRenderObjectData::StaticMeshItemRef> staticMeshIndices;
	auto staticListOf = [&](const VKRenderObjectData::StaticMeshItemRef& ref) -> const std::vector<VKRenderObjectData::SceneStaticRenderData::StaticMeshItem>&
		{
			if (ref.firstPerson)
				return ref.twoSide ? scene.transparentTwoSideFPItems : scene.transparentOneSideFPItems;
			return ref.twoSide ? twoSideItems : oneSideItems;
		};
	auto collectStaticCandidate = [&](const VKRenderObjectData::StaticMeshItemRef& ref)
		{
			const auto& items = staticListOf(ref);
			if (ref.index >= items.size())
				return;
			const auto& item = items[ref.index];
			const glm::mat4 model = ref.firstPerson ? firstPersonTransform * item.transform : item.transform;
			SortedEntry entry;
			entry.isSkinned = false;
			entry.isTwoSided = item.meshinfo.material && item.meshinfo.material->GetTwoSided();
			candidates.push_back(Candidate{ ViewDepthOfStatic(item, item.meshinfo.mesh, model), entry });
			staticMeshIndices.push_back(ref);
		};
	if (hasStatic)
	{
		for (const auto& ref : cullItems)
			collectStaticCandidate(ref);
	}
	if (hasStaticFP)
	{
		for (uint32_t i = 0; i < uint32_t(scene.transparentOneSideFPItems.size()); ++i)
			collectStaticCandidate(VKRenderObjectData::StaticMeshItemRef{ i, false, true });
		for (uint32_t i = 0; i < uint32_t(scene.transparentTwoSideFPItems.size()); ++i)
			collectStaticCandidate(VKRenderObjectData::StaticMeshItemRef{ i, true, true });
	}

	// ── skinned 候选：直接用 SkinnedPass 产出的 command（含正确 firstInstance），
	// 跳过 instanceCount==0 的（mesh/material 缺失，SkinnedPass 已经判过） ──
	auto collectSkinned = [&](std::vector<VKRenderObjectData::SceneSkinnedRenderData::SkinnedMeshItem>& skinnedItems,
		std::vector<IndirectDrawCommand>& skinnedCommands, bool isTwoSided, bool firstPerson)
		{
			const size_t count = std::min(skinnedItems.size(), skinnedCommands.size());
			for (size_t i = 0; i < count; i++)
			{
				if (skinnedCommands[i].instanceCount == 0)
					continue;
				SortedEntry entry;
				entry.isSkinned = true;
				entry.isTwoSided = isTwoSided;
				entry.command = skinnedCommands[i];
				candidates.push_back(Candidate{ ViewDepthOfSkinned(skinnedItems[i], firstPerson), entry });
			}
		};
	if (hasSkinned)
	{
		collectSkinned(skinnedOneSideItems, skinnedOneSideCommands, false, false);
		collectSkinned(skinnedTwoSideItems, skinnedTwoSideCommands, true, false);
		collectSkinned(skinnedFPOneSideItems, skinnedFPOneSideCommands, false, true);
		collectSkinned(skinnedFPTwoSideItems, skinnedFPTwoSideCommands, true, true);
	}

	// ── 按全局深度整体排序（由远到近），static 和 skinned 混在一起比较，保证跨来源交错正确 ──
	std::vector<size_t> order(candidates.size());
	std::iota(order.begin(), order.end(), 0);
	std::sort(order.begin(), order.end(),
		[&](size_t lhs, size_t rhs) { return candidates[lhs].depth > candidates[rhs].depth; });

	// ── 排序结果里，static 部分现在重新按最终顺序紧凑编号（firstInstance = 在 _renderData 里的位置），
	// skinned 部分的 command 原样保留（firstInstance 已经是正确的全局下标，不能动） ──
	_sortedEntries.reserve(candidates.size());
	auto indirectManager = IndirectDrawManager::Instance();
	size_t staticCandidateCursor = 0;	// candidates 里 static 部分的游标，用来定位 staticMeshIndices
	indirectManager->WithSharedLock(
		{ IndirectDrawManager::SharedLockType::Mesh, IndirectDrawManager::SharedLockType::Material },
		[&]()
		{
			for (size_t candidateIdx : order)
			{
				SortedEntry entry = candidates[candidateIdx].entry;
				if (entry.isSkinned)
				{
					_sortedEntries.push_back(entry);
					continue;
				}

				// static：candidates 里按 cullIndex 顺序push的，和 staticMeshIndices 下标一一对应，
				// 但 candidateIdx 是 candidates 里的绝对下标——static 部分正好是 candidates 最前面
				// cullIndex.size() 个（因为我们先 push static 再 push skinned），所以 candidateIdx
				// 直接就是 staticMeshIndices 的下标（当 candidateIdx < staticMeshIndices.size()）
				const auto ref = staticMeshIndices[candidateIdx];
				const auto& items = staticListOf(ref);
				const auto& item = items[ref.index];

				GeometryRenderData data;
				data.curTransform = ref.firstPerson ? firstPersonTransform * item.transform : item.transform;
				data.prevTransform = ref.firstPerson ? prevFirstPersonTransform * item.prevTransform : item.prevTransform;
				data.entityId = item.entityId;

				uint64_t materialIndex = 0;
				if (item.meshinfo.material && indirectManager->GetMaterialIndex_LockFree(*item.meshinfo.material, materialIndex))
					data.materialIndex = static_cast<uint32_t>(materialIndex);

				IndirectDrawCommand command{};
				IndirectDrawMeta meta;
				if (!item.meshinfo.mesh || !indirectManager->GetIndirectDrawMeta_LockFree(*item.DrawMesh(), meta))
				{
					command.instanceCount = 0;
				}
				else
				{
					command.indexCount = meta.indexCount;
					command.firstIndex = meta.firstIndex;
					command.vertexOffset = meta.vertexOffset;
					command.instanceCount = 1;
					command.firstInstance = static_cast<uint32_t>(_renderData.size());
				}

				entry.command = command;
				_renderData.push_back(data);
				_sortedEntries.push_back(entry);
			}
		});
}

void TransparentPass::UploadStaticData(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd)
{
	if (!_renderDataBlock)
		_renderDataBlock = std::make_shared<StorageBlock>();

	_renderDataBlock->WriteDataAsync(cmd, _renderData.data(), _renderData.size() * sizeof(GeometryRenderData));
	_renderDataBlock->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::StorageRead);
}

void TransparentPass::FrameBegin(RenderGraph::FrameDataRegistry& registry, RenderState& state)
{}

void TransparentPass::Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state)
{
	switch (state.option.transparentParams.mode)
	{
	case Scene3DRenderOption::TransparentMode::OIT:
	{
		// OIT 不走 PrepareSortedItems（那套 CPU 排序+紧凑数组只服务 Sorted），
		// 直接看全局（未剔除）命令数作为“这个场景有没有半透明物体”的判断，和不透明路径一致
		auto& indirect = state.indirectCommands;
		if (indirect.transparentMesh_OneSideCommand.empty() && indirect.transparentMesh_TwoSideCommand.empty()
			&& indirect.transparentMesh_OneSideFPCommand.empty() && indirect.transparentMesh_TwoSideFPCommand.empty()
			&& indirect.transparentMesh_SkinnedOneSideCommand.empty() && indirect.transparentMesh_SkinnedTwoSideCommand.empty()
			&& indirect.transparentMesh_SkinnedOneSideFPCommand.empty() && indirect.transparentMesh_SkinnedTwoSideFPCommand.empty())
			return;
		ExecuteOit(cmdCtx, registry, ctx, state);
		break;
	}
	case Scene3DRenderOption::TransparentMode::Sorted:
	{
		PrepareSortedItems(state);
		if (_sortedEntries.empty())
			return;
		ExecuteSorted(cmdCtx, registry, ctx, state);
		break;
	}
	default:
		break;
	}
}

void TransparentPass::ExecuteSorted(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state)
{
	auto targetColorBuffer = ctx.GetExternal(0);
	auto targetDepthBuffer = ctx.GetFrameLocal(0);
	auto atlasShadowMap = ctx.GetInput(0);
	if (!targetColorBuffer || !targetDepthBuffer || !atlasShadowMap)
		return;

	auto cmd = cmdCtx.GetCmd();
	auto indirectManager = IndirectDrawManager::Instance();

	targetColorBuffer->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
	targetDepthBuffer->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);

	const auto colorView = targetColorBuffer->GetImageView(vk::ImageAspectFlagBits::eColor);
	const auto depthView = targetDepthBuffer->GetImageView(vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil);

	const bool hasAnyStatic = std::any_of(_sortedEntries.begin(), _sortedEntries.end(), [](const SortedEntry& e) { return !e.isSkinned; });
	if (hasAnyStatic)
		UploadStaticData(cmd);

	const bool hasSkinnedEntries = std::any_of(_sortedEntries.begin(), _sortedEntries.end(), [](const SortedEntry& e) { return e.isSkinned; });
	bool hasSkinned = hasSkinnedEntries
		&& state.curFrameSkinnedData
		&& state.curFrameSkinnedData->skinnedMesh_VertexBuffer
		&& state.curFrameSkinnedData->skinnedMesh_VertexBuffer->buffer
		&& state.indirectCommands.ssbo_SkinnedMesh_GeometryRenderData;

	if (_sortedEntries.empty() || (!hasAnyStatic && !hasSkinned))
		return;

	DynamicViewport viewport(state.framebuffer.width, state.framebuffer.height);
	DynamicRenderInfo renderInfo;
	renderInfo
		.AddColorAttachment(colorView, vk::AttachmentLoadOp::eLoad)
		.AddDepthStencilAttachment(depthView, vk::AttachmentLoadOp::eLoad)
		.SetRenderArea(state.framebuffer.width, state.framebuffer.height);

	cmd->beginRendering(renderInfo);
	cmd->setDynamicViewport(viewport);

	// static+skinned 合并后按全局深度严格排序逐物体绘制：遇到来源切换（static↔skinned）就
	// 重新 Bind（切换 binding 2 的 GeometryRenderData）+ 重新绑定 vertex buffer，每个物体按自己
	// 材质的 GetTwoSided() 单独设置 cull mode。放弃 indirect 批量绘制，但这是保证跨正反面/
	// 跨来源物体之间混合顺序完全正确的唯一办法（和 UE 等主流引擎的做法一致：半透明排序
	// 本来就是逐物体级别的，参见 one-two-one 交错顺序问题的分析）
	{
		std::shared_ptr<VertexBufferBlock> skinnedVertices;
		if (hasSkinned)
			skinnedVertices = state.curFrameSkinnedData->skinnedMesh_VertexBuffer->buffer;

		auto makeSharedBinding = [&](bool isSkinned) -> GraphicsBindingRecord
			{
				GraphicsBindingRecord binding;
				binding.SetStorageBlock(isSkinned ? state.indirectCommands.ssbo_SkinnedMesh_GeometryRenderData : _renderDataBlock, 2);
				binding.SetCameraUnifromData(state.camera.curUBO, state.camera.prevUBO);
				binding.SetBindlessMaterialTexture(indirectManager->GetMaterialSSBO(), BindlessTextureManager::Instance());
				binding.SetUniformTexture(atlasShadowMap, vk::ImageAspectFlagBits::eDepth, 8);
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
				return binding;
			};

		// 当前已绑定的来源（-1 = 还没绑定过），避免每个物体都重新 Bind/重新绑 vertex buffer
		int boundSource = -1;	// 0 = static, 1 = skinned
		for (const SortedEntry& entry : _sortedEntries)
		{
			if (entry.command.instanceCount == 0)
				continue;
			if (entry.isSkinned && !hasSkinned)
				continue;	// 蒙皮数据没准备好（本帧没有有效的 skinnedVertices 等），跳过

			const int source = entry.isSkinned ? 1 : 0;
			if (source != boundSource)
			{
				GraphicsBindingRecord binding = makeSharedBinding(entry.isSkinned);
				_sortedShader->Bind(cmd, binding);
				cmd->bindVertexBuffers(entry.isSkinned ? skinnedVertices : indirectManager->GetVertexBlock());
				cmd->bindIndexBuffer(indirectManager->GetIndexBlock());
				boundSource = source;
			}

			cmd->setCullMode(entry.isTwoSided ? vk::CullModeFlagBits::eNone : vk::CullModeFlagBits::eBack);
			const IndirectDrawCommand& command = entry.command;
			cmd->drawIndexed(command.indexCount, command.instanceCount, command.firstIndex, command.vertexOffset, command.firstInstance);
		}
	}

	cmd->endRendering();

	cmd->SubmitToQueue();
}

void TransparentPass::ExecuteOit(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state)
{
	auto targetColorBuffer = ctx.GetExternal(0);
	auto targetDepthBuffer = ctx.GetFrameLocal(0);
	auto atlasShadowMap = ctx.GetInput(0);
	auto accumTexture = ctx.GetTemp(0);
	auto revealTexture = ctx.GetTemp(1);
	if (!targetColorBuffer || !targetDepthBuffer || !atlasShadowMap || !accumTexture || !revealTexture)
		return;

	auto cmd = cmdCtx.GetCmd();
	auto indirectManager = IndirectDrawManager::Instance();

	targetColorBuffer->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
	targetDepthBuffer->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
	accumTexture->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);
	revealTexture->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);

	const auto colorView = targetColorBuffer->GetImageView(vk::ImageAspectFlagBits::eColor);
	const auto depthView = targetDepthBuffer->GetImageView(vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil);

	DynamicViewport viewport(state.framebuffer.width, state.framebuffer.height);

	// ---------------- 累积：所有半透明不分先后地加进 accum/reveal ----------------
	{

		// 静态网格：和不透明路径一样消费 GPU 压缩绘制的结果（PreCalculatePass 产出全局
		// GeometryRenderData，HZBPass::GetOitTransparentOcclusionCulling 当帧产出压缩命令/计数），
		// 全程无 CPU 回读、不需要 PrepareStaticItems/UploadStaticData 那套排序逻辑
		// （PrepareStaticItems 现已改名 PrepareSortedItems，只服务 Sorted 模式）
		auto& indirect = state.indirectCommands;
		const size_t oneSideCount = indirect.transparentMesh_OneSideCommand.size();
		const size_t twoSideCount = indirect.transparentMesh_TwoSideCommand.size();
		const bool hasStatic = (oneSideCount > 0 || twoSideCount > 0) && indirect.ssbo_TransparentMesh_GeometryRenderData;

		// 第一人称叠加层静态半透明：全量 CPU 命令直接 drawIndexedIndirect，绑独立 GeometryRenderData
		const size_t fpOneSideCount = indirect.transparentMesh_OneSideFPCommand.size();
		const size_t fpTwoSideCount = indirect.transparentMesh_TwoSideFPCommand.size();
		const bool hasStaticFP = (fpOneSideCount > 0 || fpTwoSideCount > 0) && indirect.ssbo_TransparentMeshFP_GeometryRenderData;

		// 蒙皮网格：按正反面分两组（和不透明蒙皮一样），OIT 的混合顺序无关，各自一次
		// indirect 批量绘制即可，不需要像 Sorted 那样和 static 合并排序
		auto& skinnedOneSideCommands = state.indirectCommands.transparentMesh_SkinnedOneSideCommand;
		auto& skinnedTwoSideCommands = state.indirectCommands.transparentMesh_SkinnedTwoSideCommand;
		auto& skinnedOneSideFPCommands = state.indirectCommands.transparentMesh_SkinnedOneSideFPCommand;
		auto& skinnedTwoSideFPCommands = state.indirectCommands.transparentMesh_SkinnedTwoSideFPCommand;
		bool hasSkinned = (!skinnedOneSideCommands.empty() || !skinnedTwoSideCommands.empty()
			|| !skinnedOneSideFPCommands.empty() || !skinnedTwoSideFPCommands.empty())
			&& state.curFrameSkinnedData
			&& state.curFrameSkinnedData->skinnedMesh_VertexBuffer
			&& state.curFrameSkinnedData->skinnedMesh_VertexBuffer->buffer
			&& state.indirectCommands.ssbo_SkinnedMesh_GeometryRenderData;

		std::shared_ptr<IndirectBufferBlock> fpOneSideCommandBuffer;
		std::shared_ptr<IndirectBufferBlock> fpTwoSideCommandBuffer;
		if (hasStaticFP)
		{
			if (fpOneSideCount > 0)
			{
				uint32_t size = uint32_t(fpOneSideCount) * sizeof(IndirectDrawCommand);
				fpOneSideCommandBuffer = std::make_shared<IndirectBufferBlock>(size);
				fpOneSideCommandBuffer->WriteDataAsync(cmd, indirect.transparentMesh_OneSideFPCommand.data(), size);
				fpOneSideCommandBuffer->Barrier(cmd, BufferUsage::TransferWrite);
			}
			if (fpTwoSideCount > 0)
			{
				uint32_t size = uint32_t(fpTwoSideCount) * sizeof(IndirectDrawCommand);
				fpTwoSideCommandBuffer = std::make_shared<IndirectBufferBlock>(size);
				fpTwoSideCommandBuffer->WriteDataAsync(cmd, indirect.transparentMesh_TwoSideFPCommand.data(), size);
				fpTwoSideCommandBuffer->Barrier(cmd, BufferUsage::TransferWrite);
			}
		}

		std::shared_ptr<IndirectBufferBlock> skinnedOneSideCommandBuffer;
		std::shared_ptr<IndirectBufferBlock> skinnedTwoSideCommandBuffer;
		std::shared_ptr<IndirectBufferBlock> skinnedOneSideFPCommandBuffer;
		std::shared_ptr<IndirectBufferBlock> skinnedTwoSideFPCommandBuffer;
		if (hasSkinned)
		{
			auto uploadCommands = [&](const std::vector<IndirectDrawCommand>& commands, std::shared_ptr<IndirectBufferBlock>& out)
			{
				if (commands.empty())
					return;
				uint32_t size = uint32_t(commands.size()) * sizeof(IndirectDrawCommand);
				out = std::make_shared<IndirectBufferBlock>(size);
				out->WriteDataAsync(cmd, commands.data(), size);
				out->Barrier(cmd, BufferUsage::TransferWrite);
			};
			uploadCommands(skinnedOneSideCommands, skinnedOneSideCommandBuffer);
			uploadCommands(skinnedTwoSideCommands, skinnedTwoSideCommandBuffer);
			uploadCommands(skinnedOneSideFPCommands, skinnedOneSideFPCommandBuffer);
			uploadCommands(skinnedTwoSideFPCommands, skinnedTwoSideFPCommandBuffer);
		}

		DynamicRenderInfo oitInfo;
		oitInfo
			.AddColorAttachment(accumTexture->GetImageView(vk::ImageAspectFlagBits::eColor), vk::AttachmentLoadOp::eClear, vk::ClearColorValue{ 0.0f, 0.0f, 0.0f, 0.0f })
			.AddColorAttachment(revealTexture->GetImageView(vk::ImageAspectFlagBits::eColor), vk::AttachmentLoadOp::eClear, vk::ClearColorValue{ 1.0f, 1.0f, 1.0f, 1.0f })
			.AddDepthStencilAttachment(depthView, vk::AttachmentLoadOp::eLoad)
			.SetRenderArea(state.framebuffer.width, state.framebuffer.height);

		cmd->beginRendering(oitInfo);
		cmd->setDynamicViewport(viewport);

		GraphicsBindingRecord sharedBinding;
		sharedBinding.SetCameraUnifromData(state.camera.curUBO, state.camera.prevUBO);
		sharedBinding.SetBindlessMaterialTexture(indirectManager->GetMaterialSSBO(), BindlessTextureManager::Instance());
		sharedBinding.SetUniformTexture(atlasShadowMap, vk::ImageAspectFlagBits::eDepth, 8);
		sharedBinding.SetLightStorageData(
			state.lights.ssbo_dirLightMeta,
			state.lights.ssbo_dirLightCascade,
			state.lights.ssbo_pointLightMeta,
			state.lights.ssbo_spotLightMeta,
			state.lights.ssbo_dirLightCascadeDistances,
			state.lights.ssbo_areaLightMeta,
			RenderHelper::GetLTCMat(),
			RenderHelper::GetLTCAmp(),
			AreaLightTextureManager::Instance(), state.lights.areaShadowEvsmAtlas
		);

		// 静态网格
		if (hasStatic)
		{
			GraphicsBindingRecord binding = sharedBinding;
			binding.SetStorageBlock(indirect.ssbo_TransparentMesh_GeometryRenderData, 2);
			_oitShader->Bind(cmd, binding);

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

		// 第一人称叠加层静态网格
		if (hasStaticFP)
		{
			GraphicsBindingRecord binding = sharedBinding;
			binding.SetStorageBlock(indirect.ssbo_TransparentMeshFP_GeometryRenderData, 2);
			_oitShader->Bind(cmd, binding);

			cmd->bindVertexBuffers(indirectManager->GetVertexBlock());
			cmd->bindIndexBuffer(indirectManager->GetIndexBlock());

			if (fpOneSideCount > 0)
			{
				cmd->setCullMode(vk::CullModeFlagBits::eBack);
				cmd->drawIndexedIndirect(fpOneSideCommandBuffer, uint32_t(fpOneSideCount));
			}
			if (fpTwoSideCount > 0)
			{
				cmd->setCullMode(vk::CullModeFlagBits::eNone);
				cmd->drawIndexedIndirect(fpTwoSideCommandBuffer, uint32_t(fpTwoSideCount));
			}
		}

		// 蒙皮网格
		if (hasSkinned)
		{
			GraphicsBindingRecord binding = sharedBinding;
			binding.SetStorageBlock(state.indirectCommands.ssbo_SkinnedMesh_GeometryRenderData, 2);
			_oitShader->Bind(cmd, binding);

			cmd->bindVertexBuffers(state.curFrameSkinnedData->skinnedMesh_VertexBuffer->buffer);
			cmd->bindIndexBuffer(indirectManager->GetIndexBlock());
			if (!skinnedOneSideCommands.empty())
			{
				cmd->setCullMode(vk::CullModeFlagBits::eBack);
				cmd->drawIndexedIndirect(skinnedOneSideCommandBuffer, skinnedOneSideCommands.size());
			}
			if (!skinnedTwoSideCommands.empty())
			{
				cmd->setCullMode(vk::CullModeFlagBits::eNone);
				cmd->drawIndexedIndirect(skinnedTwoSideCommandBuffer, skinnedTwoSideCommands.size());
			}
			if (!skinnedOneSideFPCommands.empty())
			{
				cmd->setCullMode(vk::CullModeFlagBits::eBack);
				cmd->drawIndexedIndirect(skinnedOneSideFPCommandBuffer, skinnedOneSideFPCommands.size());
			}
			if (!skinnedTwoSideFPCommands.empty())
			{
				cmd->setCullMode(vk::CullModeFlagBits::eNone);
				cmd->drawIndexedIndirect(skinnedTwoSideFPCommandBuffer, skinnedTwoSideFPCommands.size());
			}
		}

		cmd->endRendering();
	}

	accumTexture->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Read);
	revealTexture->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Read);

	// ---------------- 合成：把加权平均后的颜色按普通 alpha 混合叠到场景色 ----------------
	{
		DynamicRenderInfo info;
		info
			.AddColorAttachment(colorView, vk::AttachmentLoadOp::eLoad)
			.AddDepthStencilAttachment(depthView, vk::AttachmentLoadOp::eLoad)
			.SetRenderArea(state.framebuffer.width, state.framebuffer.height);

		cmd->beginRendering(info);
		cmd->setDynamicViewport(viewport);

		GraphicsBindingRecord binding;
		binding.SetUniformTexture(accumTexture, vk::ImageAspectFlagBits::eColor, 1);
		binding.SetUniformTexture(revealTexture, vk::ImageAspectFlagBits::eColor, 2);

		_oitCompositeShader->Bind(cmd, binding);
		cmd->draw(3, 1, 0, 0);

		cmd->endRendering();
	}

	cmd->SubmitToQueue();
}

void TransparentPass::FrameEnd(RenderGraph::FrameDataRegistry& registry, RenderState& state)
{
	_sortedEntries.clear();
	_renderData.clear();
}
