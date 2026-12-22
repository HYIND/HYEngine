#include "vkstdafx.h"
#include "VulkanRenderEngine/RenderPass/HZBPass.h"
//#include "VulkanRenderEngine/General/RenderHelper.h"
//#include "VulkanRenderEngine/General/GPUTimer.h"


struct LevelData {
	uint32_t inputLevel;
	uint32_t outputLevel;
};

void RadixSortByMaterial(std::vector<uint32_t>& indices, const std::vector<VKRenderObjectData::SceneStaticRenderData::StaticMeshItem>& meshes)
{
	size_t n = indices.size();
	if (n <= 1) return;

	const int BITS = 16;
	const int RADIX = 1 << BITS;
	const int MASK = RADIX - 1;

	std::vector<uint32_t> temp(n);
	std::vector<uintptr_t> keys(n);
	std::vector<uint32_t> count(RADIX);

	// 提取材质指针值
	for (size_t i = 0; i < n; i++) {
		keys[i] = reinterpret_cast<uintptr_t>(meshes[indices[i]].meshinfo.material.get());
	}

	// 64位指针，4轮16位基数排序
	for (int shift = 0; shift < 64; shift += BITS) {
		std::fill(count.begin(), count.end(), 0);

		for (size_t i = 0; i < n; i++) {
			count[(keys[i] >> shift) & MASK]++;
		}

		uint32_t sum = 0;
		for (int i = 0; i < RADIX; i++) {
			uint32_t t = count[i];
			count[i] = sum;
			sum += t;
		}

		for (size_t i = 0; i < n; i++) {
			uint32_t key = (keys[i] >> shift) & MASK;
			temp[count[key]++] = indices[i];
		}

		indices.swap(temp);
	}
}

HZBPass::HZBPass(
	const std::string& depthVertexShaderPath,
	const std::string& depthfragmentShaderPath,
	const std::string& HZBComputerShaderPath,
	const std::string& OcclusionCullingComputerShaderPath,
	const std::string& OcclusionCullingCompactComputerShaderPath
)
{

	{
		_depthShader = std::make_shared<GraphicsPipeline>();

		GraphicsPipelineConfig config;
		config.vertexPath = depthVertexShaderPath;
		config.fragmentPath = depthfragmentShaderPath;

		config.AddVertexInputAttributeDescription(StaticMesh::GetVertexInputAttributeDescription());
		config.AddVertexInputBindingDescription(StaticMesh::GetVertexInputBindingDescription());

		config.SetDepthAttachmentFormat(vk::Format::eD32Sfloat);
		config.SetStencilAttachmentFormat(vk::Format::eUndefined);

		config
			.AddCameraUnifromDataBinding()
			.AddStorageBuffer(2);

		if (config.Validate())
			_depthShader->Create(config);
	}

	{
		_HZBShader = std::make_shared<ComputePipeline>();

		ComputePipelineConfig config;
		config.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X);
		config.AddDefineMacro("work_size_y", GlobalConfig::Global_WorkSize_Y);
		config.computePath = HZBComputerShaderPath;

		config
			.AddStorageVariableImageArray(0, 32)
			.AddPushConstant(sizeof(LevelData));

		if (config.Validate())
			_HZBShader->Create(config);
	}

	{
		_occlusionCullShader = std::make_shared<ComputePipeline>();

		ComputePipelineConfig config;
		config.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X * GlobalConfig::Global_WorkSize_Y);
		config.AddDefineMacro("work_size_y", 1);
		config.computePath = OcclusionCullingComputerShaderPath;

		config
			.AddCameraUnifromDataBinding()
			.AddStorageBuffer(2)
			.AddStorageBuffer(3)
			.AddUnifromBuffer(4)
			.AddUnifromTexture(5);

		if (config.Validate())
			_occlusionCullShader->Create(config);
	}

	{
		// 不透明 GPU 压缩绘制剔除：binding 2 WorldAABB（全局，PreCalculatePass 已上传）、
		// binding 3 本侧源命令、binding 4 OccData UBO（viewProj+6平面+尺寸+偏移）、
		// binding 5 HZB 深度图、binding 6 压缩输出命令、binding 7 原子计数
		_occlusionCullCompactShader = std::make_shared<ComputePipeline>();

		ComputePipelineConfig config;
		config.AddDefineMacro("work_size_x", GlobalConfig::Global_WorkSize_X * GlobalConfig::Global_WorkSize_Y);
		config.AddDefineMacro("work_size_y", 1);
		config.computePath = OcclusionCullingCompactComputerShaderPath;

		config
			.AddStorageBuffer(2)
			.AddStorageBuffer(3)
			.AddUnifromBuffer(4)
			.AddUnifromTexture(5)
			.AddStorageBuffer(6)
			.AddStorageBuffer(7);

		if (config.Validate())
			_occlusionCullCompactShader->Create(config);
	}

}

HZBPass::~HZBPass() {}

void HZBPass::Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state)
{
	auto depthMap = ctx.GetTemp(0);
	auto HZBMap = ctx.GetOutput(0);
	auto HZBMinMap = ctx.GetOutput(1);

	auto& opaqueFrustumObjectIndex = registry.Get<std::vector<uint32_t>>("opaqueFrustumObjectIndex");

	auto cmd = cmdCtx.GetCmd();

	DrawDepthMap(cmd, registry, depthMap, state);
	DrawHZB(cmd, registry, depthMap, HZBMap, HZBMinMap, state);

	GetOpaqueOcclusionCulling(cmd, registry, HZBMap, state);
	GetTransparentOcclusionCulling(cmd, registry, HZBMap, state);

	if (cmd->IsRecording())
		cmd->SubmitToQueue();
}

void HZBPass::FrameBegin(RenderGraph::FrameDataRegistry& registry, RenderState& state)
{
	Frustum& frustum = state.camera.frustum;

	{
		auto& scene = state.objects.sceneStaticRenderData;
		using StaticMeshItem = VKRenderObjectData::SceneStaticRenderData::StaticMeshItem;

		// 两个正反面列表按 oneSide 在前、twoSide 在后的顺序拼成一条扁平序列：
		// 扁平下标 < oneSideCount 落在 opaqueOneSideItems，否则落在 opaqueTwoSideItems
		const size_t oneSideCount = scene.opaqueOneSideItems.size();
		const size_t totalCount = oneSideCount + scene.opaqueTwoSideItems.size();

		// 不用 vector<bool>：它按位压缩，相邻元素共用一个字，下面 par_unseq 并发写不同下标也会互相覆盖（数据竞争）。
		// uint8_t 每个元素是独立的字节，并发写各自的下标没有问题
		std::vector<uint8_t> opaqueFrustumCullResult;
		std::vector<uint32_t> opaqueFrustumObjectIndex;
		std::vector<AABB> opaqueFrustumObjectMeshaabbs;
		std::vector<glm::mat4> opaqueFrustumObjectTransforms;
		std::vector<int> opaqueFrustumOcclusionCullResult;

		if (totalCount > 0)
		{
			opaqueFrustumCullResult.resize(totalCount, 0);
			opaqueFrustumObjectMeshaabbs.resize(totalCount);

			auto cullList = [&](const std::vector<StaticMeshItem>& items, size_t base)
			{
				std::for_each(std::execution::par_unseq, items.begin(), items.end(),
					[&](const StaticMeshItem& item)
					{
						uint32_t meshIndex = uint32_t(&item - items.data() + base);

						AABB aabbworld = item.meshinfo.mesh->GetAABB();
						aabbworld.MakeTransform(item.transform);

						opaqueFrustumObjectMeshaabbs[meshIndex] = aabbworld;
						opaqueFrustumCullResult[meshIndex] = !frustum.IsAABBOnFrustum(aabbworld);
					});
			};
			cullList(scene.opaqueOneSideItems, 0);
			cullList(scene.opaqueTwoSideItems, oneSideCount);
		}

		auto opaqueItemAt = [&](uint32_t flatIndex) -> const StaticMeshItem&
		{
			return flatIndex < oneSideCount
				? scene.opaqueOneSideItems[flatIndex]
				: scene.opaqueTwoSideItems[flatIndex - oneSideCount];
		};

		opaqueFrustumObjectIndex.reserve(totalCount);
		opaqueFrustumObjectTransforms.reserve(totalCount);
		size_t writePos = 0;
		for (size_t i = 0; i < totalCount; i++)
		{
			if (opaqueFrustumCullResult[i]) continue;

			if (writePos != i)
				opaqueFrustumObjectMeshaabbs[writePos] = opaqueFrustumObjectMeshaabbs[i];

			opaqueFrustumObjectIndex.push_back(uint32_t(i));
			opaqueFrustumObjectTransforms.push_back(opaqueItemAt(uint32_t(i)).transform);
			writePos++;
		}

		opaqueFrustumOcclusionCullResult.resize(writePos, 0);
		opaqueFrustumObjectMeshaabbs.resize(writePos);

		auto& commands = registry.Get<std::vector<IndirectDrawCommand>>("commands");

		auto indirectManager = IndirectDrawManager::Instance();
		commands.resize(opaqueFrustumObjectIndex.size());

		indirectManager->WithSharedLock(
			{ IndirectDrawManager::SharedLockType::Mesh },
			[&]()
			{
				std::for_each(std::execution::par_unseq, opaqueFrustumObjectIndex.begin(), opaqueFrustumObjectIndex.end(),
					[&](uint32_t& meshIndex)-> void
					{
						size_t inedx = &meshIndex - opaqueFrustumObjectIndex.data();
						IndirectDrawCommand& command = commands[inedx];

						const auto& item = opaqueItemAt(meshIndex);

						IndirectDrawMeta meta;
						if (!indirectManager->GetIndirectDrawMeta_LockFree(*(item.DrawMesh()), meta))
						{
							command.instanceCount = 0;
							return;
						}

						command.indexCount = meta.indexCount;
						command.firstIndex = meta.firstIndex;
						command.vertexOffset = meta.vertexOffset;
						command.instanceCount = 1;
						command.firstInstance = inedx;
					});
			});

		registry.Store("opaqueFrustumCullResult", std::move(opaqueFrustumCullResult));
		registry.Store("opaqueFrustumObjectIndex", std::move(opaqueFrustumObjectIndex));
		registry.Store("opaqueFrustumObjectMeshaabbs", std::move(opaqueFrustumObjectMeshaabbs));
		registry.Store("opaqueFrustumObjectTransforms", std::move(opaqueFrustumObjectTransforms));
		registry.Store("opaqueFrustumOcclusionCullResult", std::move(opaqueFrustumOcclusionCullResult));
	}

	if (state.option.flags.drawTransparent)
	{
		auto& scene = state.objects.sceneStaticRenderData;
		using StaticMeshItem = VKRenderObjectData::SceneStaticRenderData::StaticMeshItem;
		using StaticMeshItemRef = VKRenderObjectData::StaticMeshItemRef;

		const size_t oneSideCount = scene.transparentOneSideItems.size();
		const size_t totalCount = oneSideCount + scene.transparentTwoSideItems.size();

		std::vector<StaticMeshItemRef> transparentFrustumObjectIndex;
		std::vector<AABB> transparentObjectMeshaabbs;

		if (totalCount > 0)
		{
			// 同上：并发写，不能用 vector<bool>
			std::vector<uint8_t> transparentCullResult(totalCount, 0);
			transparentObjectMeshaabbs.resize(totalCount);

			auto cullList = [&](const std::vector<StaticMeshItem>& items, size_t base)
			{
				std::for_each(std::execution::par_unseq, items.begin(), items.end(),
					[&](const StaticMeshItem& item)
					{
						uint32_t meshIndex = uint32_t(&item - items.data() + base);

						AABB aabbworld = item.meshinfo.mesh->GetAABB();
						aabbworld.MakeTransform(item.transform);

						transparentObjectMeshaabbs[meshIndex] = aabbworld;
						transparentCullResult[meshIndex] = !frustum.IsAABBOnFrustum(aabbworld);
					});
			};
			cullList(scene.transparentOneSideItems, 0);
			cullList(scene.transparentTwoSideItems, oneSideCount);

			size_t transparentWritePos = 0;
			for (size_t i = 0; i < totalCount; i++)
			{
				if (transparentCullResult[i]) continue;

				if (transparentWritePos != i)
					transparentObjectMeshaabbs[transparentWritePos] = transparentObjectMeshaabbs[i];

				transparentFrustumObjectIndex.push_back(StaticMeshItemRef{
					.index = uint32_t(i < oneSideCount ? i : i - oneSideCount),
					.twoSide = i >= oneSideCount
				});
				transparentWritePos++;
			}

			transparentObjectMeshaabbs.resize(transparentWritePos);
		}
		registry.Store("transparentFrustumObjectIndex", std::move(transparentFrustumObjectIndex));
		registry.Store("transparentObjectMeshaabbs", std::move(transparentObjectMeshaabbs));
	}

}

void HZBPass::FrameEnd(RenderGraph::FrameDataRegistry& registry, RenderState& state)
{}

uint32_t HZBPass::GetMaxLevel() const
{
	return _maxLevel;
}

void HZBPass::DrawDepthMap(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderGraph::FrameDataRegistry& registry, std::shared_ptr<Texture2D>& depthMap, RenderState& state)
{
	auto& opaqueFrustumObjectTransforms = registry.Get<std::vector<glm::mat4>>("opaqueFrustumObjectTransforms");
	auto& opaqueFrustumObjectIndex = registry.Get<std::vector<uint32_t>>("opaqueFrustumObjectIndex");

	GraphicsBindingRecord depthShaderBinding;

	auto& commands = registry.Get<std::vector<IndirectDrawCommand>>("commands");

	auto transform_ssbo = depthShaderBinding.GetStorageBlock(2);
	transform_ssbo->WriteDataAsync(cmd, opaqueFrustumObjectTransforms.data(), opaqueFrustumObjectTransforms.size() * sizeof(glm::mat4));

	auto indirectCommandBuffer = registry.GetIndirectBlock("indirectCommandBuffer");
	indirectCommandBuffer->WriteDataAsync(cmd, commands.data(), commands.size() * sizeof(IndirectDrawCommand));

	transform_ssbo->Barrier(cmd, BufferUsage::TransferWrite);
	indirectCommandBuffer->Barrier(cmd, BufferUsage::TransferWrite);

	{
		vk::BufferMemoryBarrier bufferBarrier{};
		bufferBarrier
			.setBuffer(transform_ssbo->GetBuffer()->GetHandle())
			.setOffset(0)
			.setSize(vk::WholeSize)
			.setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
			.setDstAccessMask(vk::AccessFlagBits::eShaderRead);
		cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eVertexShader, bufferBarrier);
	}

	{
		vk::BufferMemoryBarrier bufferBarrier{};
		bufferBarrier
			.setBuffer(indirectCommandBuffer->GetBuffer()->GetHandle())
			.setOffset(0)
			.setSize(vk::WholeSize)
			.setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
			.setDstAccessMask(vk::AccessFlagBits::eIndirectCommandRead);
		cmd->pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eDrawIndirect, bufferBarrier);
	}


	cmd->setDynamicViewport(depthMap->GetWidth(), depthMap->GetHeight());

	depthMap->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Write);

	DynamicRenderInfo renderingInfo;
	renderingInfo
		.SetRenderArea(state.framebuffer.width, state.framebuffer.height)
		.AddDepthAttachment(depthMap->GetImageView(vk::ImageAspectFlagBits::eDepth));
	cmd->beginRendering(renderingInfo);

	depthShaderBinding.SetCameraUnifromData(state.camera.curUBO, state.camera.prevUBO);

	_depthShader->Bind(cmd, depthShaderBinding);

	auto manager = IndirectDrawManager::Instance();

	cmd->bindVertexBuffers(manager->GetVertexBlock());
	cmd->bindIndexBuffer(manager->GetIndexBlock());
	cmd->drawIndexedIndirect(indirectCommandBuffer, commands.size());

	cmd->endRendering();
}

void HZBPass::DrawHZB(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderGraph::FrameDataRegistry& registry, std::shared_ptr<Texture2D>& depthMap, std::shared_ptr<Texture2D>& HZBMap, std::shared_ptr<Texture2D>& HZBMinMap, RenderState& state)
{
	Texture2D::CopyTextureAsync(cmd, depthMap, HZBMap);
	Texture2D::CopyTextureAsync(cmd, depthMap, HZBMinMap);

	auto width = depthMap->GetWidth();
	auto height = depthMap->GetHeight();

	std::vector<BindingRecord::StorageImageEntry> entrys;
	entrys.reserve(_maxLevel * 2);
	for (uint32_t level = 0; level < _maxLevel; level++)
	{
		entrys.push_back(BindingRecord::StorageImageEntry{ .texture = HZBMap, .aspect = vk::ImageAspectFlagBits::eDepth, .baseLevel = level ,.levelCount = 1 });
		entrys.push_back(BindingRecord::StorageImageEntry{ .texture = HZBMinMap, .aspect = vk::ImageAspectFlagBits::eDepth, .baseLevel = level ,.levelCount = 1 });
	}

	LevelData data;

	ComputeBindingRecord HZBShaderBinding;

	HZBShaderBinding.SetStorageImageArray(entrys, 0);
	_HZBShader->Bind(cmd, HZBShaderBinding);

	for (uint32_t level = 1; level < _maxLevel; level++) {
		uint32_t prevW = std::max(1u, width >> (level - 1));
		uint32_t prevH = std::max(1u, height >> (level - 1));
		uint32_t currW = std::max(1u, width >> level);
		uint32_t currH = std::max(1u, height >> level);

		data.inputLevel = level - 1;
		data.outputLevel = level;

		_HZBShader->SetPushConstants(cmd, &data, sizeof(data));
		cmd->dispatch((currW + GlobalConfig::Global_WorkSize_X - 1) / GlobalConfig::Global_WorkSize_X, (currH + GlobalConfig::Global_WorkSize_Y - 1) / GlobalConfig::Global_WorkSize_Y, 1);

		if (level < _maxLevel - 1)
		{
			HZBMap->Barrier(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);
			HZBMinMap->Barrier(cmd, nullptr, ImageLayout::BindStage::Compute, ImageLayout::BindUsage::Read);
		}
	}

	//for (uint32_t level = 0; level < _maxLevel; level++)
	//	DrawTexture(HZBMap, std::format("temp/HZBMap{}.png", level), level);
}

void HZBPass::DispatchCompactOcclusionCulling(
	const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd,
	std::shared_ptr<Texture2D>& HZBMap,
	RenderState& state,
	size_t count,
	uint32_t globalOffset,
	const std::shared_ptr<StorageBlock>& worldAABB,
	const std::shared_ptr<StorageBlock>& sourceCommand,
	std::shared_ptr<IndirectBufferBlock>& compactedCommand,
	std::shared_ptr<IndirectBufferBlock>& drawCount)
{
	if (count == 0)
		return;

	struct alignas(16) OccData {
		glm::mat4 viewProj;
		glm::vec4 frustumPlanes[6];
		glm::ivec2 depthMapSize;
		int count;
		int maxLevel;
		uint32_t globalOffset;
		uint32_t occlusionEnabled;
	};

	Frustum& frustum = state.camera.frustum;
	const glm::vec4 frustumPlanes[6] = {
		glm::vec4(frustum.nearFace.normal, frustum.nearFace.distance),
		glm::vec4(frustum.farFace.normal, frustum.farFace.distance),
		glm::vec4(frustum.leftFace.normal, frustum.leftFace.distance),
		glm::vec4(frustum.rightFace.normal, frustum.rightFace.distance),
		glm::vec4(frustum.topFace.normal, frustum.topFace.distance),
		glm::vec4(frustum.bottomFace.normal, frustum.bottomFace.distance)
	};
	const uint32_t occlusionEnabled = state.option.flags.calculateOcclusionCulling ? 1u : 0u;
	const glm::mat4 viewProj = state.camera.projection * state.camera.view;

	if (!compactedCommand)
		compactedCommand = std::make_shared<IndirectBufferBlock>();
	compactedCommand->SetSizeAsync(cmd, count * sizeof(IndirectDrawCommand));

	if (!drawCount)
		drawCount = std::make_shared<IndirectBufferBlock>();
	uint32_t zero = 0;
	drawCount->WriteDataAsync(cmd, &zero, sizeof(uint32_t));
	drawCount->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::StorageWrite);

	OccData data{
		.viewProj = viewProj,
		.depthMapSize = HZBMap->GetSize(),
		.count = int(count),
		.maxLevel = int(HZBMap->GetMaxLevel()),
		.globalOffset = globalOffset,
		.occlusionEnabled = occlusionEnabled
	};
	std::copy(std::begin(frustumPlanes), std::end(frustumPlanes), data.frustumPlanes);

	ComputeBindingRecord binding;
	binding.SetStorageBlock(worldAABB, 2);
	binding.SetStorageBlock(sourceCommand, 3);
	auto occDataBlock = binding.GetUniformBlock(4);
	binding.SetUniformTexture(HZBMap, vk::ImageAspectFlagBits::eDepth, 5);
	binding.SetStorageBlock(compactedCommand, 6);
	binding.SetStorageBlock(drawCount, 7);

	occDataBlock->WriteDataAsync(cmd, &data, sizeof(data));
	occDataBlock->Barrier(cmd, BufferUsage::TransferWrite);

	_occlusionCullCompactShader->Bind(cmd, binding);
	cmd->dispatch((uint32_t(count) + GlobalConfig::Global_WorkSize_X * GlobalConfig::Global_WorkSize_Y - 1) / (GlobalConfig::Global_WorkSize_X * GlobalConfig::Global_WorkSize_Y), 1, 1);

	compactedCommand->Barrier(cmd, BufferUsage::StorageWrite, BufferUsage::IndirectRead);
	drawCount->Barrier(cmd, BufferUsage::StorageWrite, BufferUsage::IndirectRead);
}

void HZBPass::GetOpaqueOcclusionCulling(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderGraph::FrameDataRegistry& registry, std::shared_ptr<Texture2D>& HZBMap, RenderState& state)
{
	// GPU 压缩绘制剔除：视锥 + 遮挡一次在 compute shader 里做完，可见物体的 IndirectDrawCommand
	// 原子压缩进输出 buffer，可见计数原子累加，全程无 CPU 回读、无 CPU-GPU 同步点。
	// oneSide/twoSide 各发一次独立 dispatch（方案二），都直接读 PreCalculatePass 已经上传好的
	// 全局 WorldAABB / 各自的全量源命令，不依赖本函数之前基于 flat 顺序的视锥剔除结果。
	auto& indirect = state.indirectCommands;
	const size_t oneSideCount = indirect.staticMesh_OneSideCommand.size();
	const size_t twoSideCount = indirect.staticMesh_TwoSideCommand.size();

	if (oneSideCount == 0 && twoSideCount == 0)
		return;

	DispatchCompactOcclusionCulling(cmd, HZBMap, state, oneSideCount, 0u,
		indirect.ssbo_StaticMesh_WorldAABB, indirect.ssbo_StaticMesh_OneSideSourceCommand,
		indirect.ssbo_StaticMesh_OneSideCompactedCommand, indirect.ssbo_StaticMesh_OneSideDrawCount);
	DispatchCompactOcclusionCulling(cmd, HZBMap, state, twoSideCount, uint32_t(oneSideCount),
		indirect.ssbo_StaticMesh_WorldAABB, indirect.ssbo_StaticMesh_TwoSideSourceCommand,
		indirect.ssbo_StaticMesh_TwoSideCompactedCommand, indirect.ssbo_StaticMesh_TwoSideDrawCount);
}

void HZBPass::GetOitTransparentOcclusionCulling(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderGraph::FrameDataRegistry& registry, std::shared_ptr<Texture2D>& HZBMap, RenderState& state)
{
	// 和 GetOpaqueOcclusionCulling 完全同样的机制，只是数据源是半透明物体（PreCalculatePass::
	// AnlysisTransparentIndirectCommands 产出的全局 WorldAABB/源命令）。OIT 的 accum/reveal 混合
	// 本身顺序无关，不需要像 Sorted 那样保留全局深度排序，可以直接用这套批量压缩绘制
	auto& indirect = state.indirectCommands;
	const size_t oneSideCount = indirect.transparentMesh_OneSideCommand.size();
	const size_t twoSideCount = indirect.transparentMesh_TwoSideCommand.size();

	if (oneSideCount == 0 && twoSideCount == 0)
		return;

	DispatchCompactOcclusionCulling(cmd, HZBMap, state, oneSideCount, 0u,
		indirect.ssbo_TransparentMesh_WorldAABB, indirect.ssbo_TransparentMesh_OneSideSourceCommand,
		indirect.ssbo_TransparentMesh_OneSideCompactedCommand, indirect.ssbo_TransparentMesh_OneSideDrawCount);
	DispatchCompactOcclusionCulling(cmd, HZBMap, state, twoSideCount, uint32_t(oneSideCount),
		indirect.ssbo_TransparentMesh_WorldAABB, indirect.ssbo_TransparentMesh_TwoSideSourceCommand,
		indirect.ssbo_TransparentMesh_TwoSideCompactedCommand, indirect.ssbo_TransparentMesh_TwoSideDrawCount);
}

void HZBPass::GetTransparentOcclusionCulling(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderGraph::FrameDataRegistry& registry, std::shared_ptr<Texture2D>& HZBMap, RenderState& state)
{
	if (!state.option.flags.drawTransparent)
		return;

	if (state.option.transparentParams.mode == Scene3DRenderOption::TransparentMode::OIT)
		GetOitTransparentOcclusionCulling(cmd, registry, HZBMap, state);
	else
		GetSortedTransparentOcclusionCulling(cmd, registry, HZBMap, state);
}

void HZBPass::GetSortedTransparentOcclusionCulling(const std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd, RenderGraph::FrameDataRegistry& registry, std::shared_ptr<Texture2D>& HZBMap, RenderState& state)
{
	auto& transparentIndex = state.objects.sceneStaticRenderData.sortedTransparentCullItems;
	transparentIndex.clear();

	auto& transparentFrustumIndex = registry.Get<std::vector<VKRenderObjectData::StaticMeshItemRef>>("transparentFrustumObjectIndex");
	if (!state.option.flags.calculateOcclusionCulling)
	{
		transparentIndex.assign(transparentFrustumIndex.begin(), transparentFrustumIndex.end());
		return;
	}

	auto& transparentObjectMeshaabbs = registry.Get<std::vector<AABB>>("transparentObjectMeshaabbs");
	const size_t transparentCount = transparentObjectMeshaabbs.size();

	if (transparentCount == 0)
		return;

	std::vector<int> transparentCullResult(transparentCount, 0);

	struct alignas(16) OccData {
		glm::mat4 viewProj;
		glm::ivec2 depthMapSize;
		int count;
		int maxLevel;
	};
	OccData data{
		.viewProj = state.camera.projection * state.camera.view,
		.depthMapSize = HZBMap->GetSize(),
		.count = int(transparentCount),
		.maxLevel = int(HZBMap->GetMaxLevel())
	};

	ComputeBindingRecord occlusionCullShaderBinding;
	occlusionCullShaderBinding.SetUniformBlock(state.camera.curUBO, GeneralBindingPoint::Camera_Cur);
	occlusionCullShaderBinding.SetUniformBlock(state.camera.prevUBO, GeneralBindingPoint::Camera_Prev);
	auto aabb_ssbo = occlusionCullShaderBinding.GetStorageBlock(2);
	auto result_ssbo = occlusionCullShaderBinding.GetStorageBlock(3);
	auto occDataBlock = occlusionCullShaderBinding.GetUniformBlock(4);

	aabb_ssbo->WriteDataAsync(cmd, transparentObjectMeshaabbs.data(), transparentObjectMeshaabbs.size() * sizeof(AABB));
	result_ssbo->SetSizeAsync(cmd, transparentCullResult.size() * sizeof(int));
	occDataBlock->WriteDataAsync(cmd, &data, sizeof(data));

	aabb_ssbo->Barrier(cmd, BufferUsage::TransferWrite);
	occDataBlock->Barrier(cmd, BufferUsage::TransferWrite);

	occlusionCullShaderBinding.SetUniformTexture(HZBMap, vk::ImageAspectFlagBits::eDepth, 5);

	_occlusionCullShader->Bind(cmd, occlusionCullShaderBinding);
	cmd->dispatch((transparentCount + GlobalConfig::Global_WorkSize_X * GlobalConfig::Global_WorkSize_Y - 1) / (GlobalConfig::Global_WorkSize_X * GlobalConfig::Global_WorkSize_Y), 1, 1);

	// 剔除结果由 compute 写入，回读拷贝（transfer）之前要等写完并可见
	result_ssbo->Barrier(cmd, BufferUsage::StorageWrite, BufferUsage::TransferRead);

	// 内含隐式Submit
	result_ssbo->GetBuffer()->Readback(cmd, transparentCullResult.data(), transparentCullResult.size() * sizeof(int));

	transparentIndex.reserve(transparentCount);
	for (size_t i = 0; i < transparentCount; i++)
	{
		if (transparentCullResult[i] > 0) continue;
		transparentIndex.push_back(transparentFrustumIndex[i]);
	}
}
