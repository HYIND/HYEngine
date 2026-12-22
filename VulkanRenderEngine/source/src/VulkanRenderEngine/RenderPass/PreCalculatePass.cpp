#include "vkstdafx.h"
#include "VulkanRenderEngine/RenderPass/PreCalculatePass.h"
#include "VulkanRenderEngine/GlobalConfig.h"
#include "SpinLock.h"
#include <algorithm>

using VKRenderObjectData::SceneStaticRenderData;

PreCalculatePass::PreCalculatePass()
{}

PreCalculatePass::~PreCalculatePass()
{}

void PreCalculatePass::Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state)
{
	auto cmd = cmdCtx.GetCmd();
	Execute(cmd, state);
	cmd->SubmitToQueue();
}

void PreCalculatePass::Execute(const std::shared_ptr<VKWrapper::VKCommandBuffer> cmd, RenderState& state)
{
	if (!cmd) return;

	std::vector<TransAndMaterialIndex> staticMesh_TransformAndMaterialIndices;
	std::vector<AABB> staticMesh_AABB;
	std::vector<GeometryRenderData> staticMesh_GeometryRenderData;
	AnlysisIndirectCommands(state, staticMesh_TransformAndMaterialIndices, staticMesh_AABB, staticMesh_GeometryRenderData);

	if (!state.indirectCommands.ssbo_StaticMesh_TransformAndMaterialIndices)
		state.indirectCommands.ssbo_StaticMesh_TransformAndMaterialIndices = std::make_shared<StorageBlock>();
	state.indirectCommands.ssbo_StaticMesh_TransformAndMaterialIndices->WriteDataAsync(cmd, staticMesh_TransformAndMaterialIndices.data(), staticMesh_TransformAndMaterialIndices.size() * sizeof(TransAndMaterialIndex));
	if (!state.indirectCommands.ssbo_StaticMesh_WorldAABB)
		state.indirectCommands.ssbo_StaticMesh_WorldAABB = std::make_shared<StorageBlock>();
	state.indirectCommands.ssbo_StaticMesh_WorldAABB->WriteDataAsync(cmd, staticMesh_AABB.data(), staticMesh_AABB.size() * sizeof(AABB));
	if (!state.indirectCommands.ssbo_StaticMesh_GeometryRenderData)
		state.indirectCommands.ssbo_StaticMesh_GeometryRenderData = std::make_shared<StorageBlock>();
	state.indirectCommands.ssbo_StaticMesh_GeometryRenderData->WriteDataAsync(cmd, staticMesh_GeometryRenderData.data(), staticMesh_GeometryRenderData.size() * sizeof(GeometryRenderData));

	// First-person overlay
	{
		auto& scene = state.objects.sceneStaticRenderData;
		std::vector<GeometryRenderData> fpGeometryRenderData;
		AnlysisFPIndirectCommands(
			state.camera.firstPersonTransform,
			state.camera.prevFirstPersonTransform,
			scene.opaqueOneSideFPItems, scene.opaqueTwoSideFPItems,
			state.indirectCommands.staticMesh_OneSideFPCommand,
			state.indirectCommands.staticMesh_TwoSideFPCommand,
			fpGeometryRenderData);

		if (!state.indirectCommands.ssbo_StaticMeshFP_GeometryRenderData)
			state.indirectCommands.ssbo_StaticMeshFP_GeometryRenderData = std::make_shared<StorageBlock>();
		state.indirectCommands.ssbo_StaticMeshFP_GeometryRenderData->WriteDataAsync(cmd, fpGeometryRenderData.data(), fpGeometryRenderData.size() * sizeof(GeometryRenderData));
	}

	// 不透明 GPU 压缩绘制：把全局源命令（CPU vector，上面 AnlysisIndirectCommands 已经填好）
	// 也镜像一份到 GPU，供 HZBPass::GetOpaqueOcclusionCulling 的压缩 compute shader 读取
	auto& oneSideCommands = state.indirectCommands.staticMesh_OneSideCommand;
	auto& twoSideCommands = state.indirectCommands.staticMesh_TwoSideCommand;

	if (!state.indirectCommands.ssbo_StaticMesh_OneSideSourceCommand)
		state.indirectCommands.ssbo_StaticMesh_OneSideSourceCommand = std::make_shared<StorageBlock>();
	state.indirectCommands.ssbo_StaticMesh_OneSideSourceCommand->WriteDataAsync(cmd, oneSideCommands.data(), oneSideCommands.size() * sizeof(IndirectDrawCommand));

	if (!state.indirectCommands.ssbo_StaticMesh_TwoSideSourceCommand)
		state.indirectCommands.ssbo_StaticMesh_TwoSideSourceCommand = std::make_shared<StorageBlock>();
	state.indirectCommands.ssbo_StaticMesh_TwoSideSourceCommand->WriteDataAsync(cmd, twoSideCommands.data(), twoSideCommands.size() * sizeof(IndirectDrawCommand));

	{
		std::vector<ShadowViewDrawData*> views;
		for (auto& info : state.lights.dirLightInfos)
		{
			if (!info)
				continue;
			for (auto& cascade : info->cascades)
				views.push_back(&cascade.shadowDraw);
		}

		for (auto& info : state.lights.spotLightInfos)
			if (info)
				views.push_back(&info->shadowDraw);

		for (auto& info : state.lights.pointLightInfos)
		{
			if (!info)
				continue;
			for (auto& view : info->shadowDraw)
				views.push_back(&view);
		}

		for (auto& info : state.lights.areaLightInfos)
			if (info)
				views.push_back(&info->shadowDraw);

		if (!views.empty())
		{
			using SharedLockType = IndirectDrawManager::SharedLockType;

			// 一把读锁罩住全部 view：FillShadowViewCommands 里只做无锁查表，不需要各自加锁
			IndirectDrawManager::Instance()->WithSharedLock(
				{ SharedLockType::Mesh },
				[&]()
				{
					std::for_each(std::execution::par, views.begin(), views.end(),
						[&](ShadowViewDrawData* view) { FillShadowViewCommands(state, *view); });
				});
		}
	}

	// 半透明 OIT 专用：只在 OIT 模式下才有意义，Sorted 模式跳过以省掉每帧这份分析和上传的开销
	if (state.option.transparentParams.mode == Scene3DRenderOption::TransparentMode::OIT)
	{
		std::vector<AABB> transparentMesh_AABB;
		std::vector<GeometryRenderData> transparentMesh_GeometryRenderData;
		AnlysisTransparentIndirectCommands(state, transparentMesh_AABB, transparentMesh_GeometryRenderData);

		if (!state.indirectCommands.ssbo_TransparentMesh_WorldAABB)
			state.indirectCommands.ssbo_TransparentMesh_WorldAABB = std::make_shared<StorageBlock>();
		state.indirectCommands.ssbo_TransparentMesh_WorldAABB->WriteDataAsync(cmd, transparentMesh_AABB.data(), transparentMesh_AABB.size() * sizeof(AABB));

		if (!state.indirectCommands.ssbo_TransparentMesh_GeometryRenderData)
			state.indirectCommands.ssbo_TransparentMesh_GeometryRenderData = std::make_shared<StorageBlock>();
		state.indirectCommands.ssbo_TransparentMesh_GeometryRenderData->WriteDataAsync(cmd, transparentMesh_GeometryRenderData.data(), transparentMesh_GeometryRenderData.size() * sizeof(GeometryRenderData));

		auto& transparentOneSideCommands = state.indirectCommands.transparentMesh_OneSideCommand;
		auto& transparentTwoSideCommands = state.indirectCommands.transparentMesh_TwoSideCommand;

		if (!state.indirectCommands.ssbo_TransparentMesh_OneSideSourceCommand)
			state.indirectCommands.ssbo_TransparentMesh_OneSideSourceCommand = std::make_shared<StorageBlock>();
		state.indirectCommands.ssbo_TransparentMesh_OneSideSourceCommand->WriteDataAsync(cmd, transparentOneSideCommands.data(), transparentOneSideCommands.size() * sizeof(IndirectDrawCommand));

		if (!state.indirectCommands.ssbo_TransparentMesh_TwoSideSourceCommand)
			state.indirectCommands.ssbo_TransparentMesh_TwoSideSourceCommand = std::make_shared<StorageBlock>();
		state.indirectCommands.ssbo_TransparentMesh_TwoSideSourceCommand->WriteDataAsync(cmd, transparentTwoSideCommands.data(), transparentTwoSideCommands.size() * sizeof(IndirectDrawCommand));

		// Static transparent first-person overlay (OIT path only)
		auto& scene = state.objects.sceneStaticRenderData;
		std::vector<GeometryRenderData> fpTransparentGeometryRenderData;
		AnlysisFPIndirectCommands(
			state.camera.firstPersonTransform,
			state.camera.prevFirstPersonTransform,
			scene.transparentOneSideFPItems, scene.transparentTwoSideFPItems,
			state.indirectCommands.transparentMesh_OneSideFPCommand,
			state.indirectCommands.transparentMesh_TwoSideFPCommand,
			fpTransparentGeometryRenderData);

		if (!state.indirectCommands.ssbo_TransparentMeshFP_GeometryRenderData)
			state.indirectCommands.ssbo_TransparentMeshFP_GeometryRenderData = std::make_shared<StorageBlock>();
		state.indirectCommands.ssbo_TransparentMeshFP_GeometryRenderData->WriteDataAsync(cmd, fpTransparentGeometryRenderData.data(), fpTransparentGeometryRenderData.size() * sizeof(GeometryRenderData));
	}
}

void PreCalculatePass::AnlysisTransparentIndirectCommands(RenderState& state, std::vector<AABB>& worldAABBs, std::vector<GeometryRenderData>& geometryRenderData)
{
	auto indirectManager = IndirectDrawManager::Instance();

	auto& scene = state.objects.sceneStaticRenderData;

	auto& oneSideCommands = state.indirectCommands.transparentMesh_OneSideCommand;
	auto& twoSideCommands = state.indirectCommands.transparentMesh_TwoSideCommand;

	struct ProcessDatas {
		std::vector<SceneStaticRenderData::StaticMeshItem>& items;
		std::vector<IndirectDrawCommand>& commands;
	};
	std::vector<ProcessDatas> processDatas = {
		{ scene.transparentOneSideItems, oneSideCommands },
		{ scene.transparentTwoSideItems, twoSideCommands }
	};

	size_t totalCount = 0;
	for (auto& data : processDatas)
		totalCount += data.items.size();

	worldAABBs.resize(totalCount);
	geometryRenderData.resize(totalCount);

	size_t startInedx = 0;

	for (auto& data : processDatas)
	{
		auto& items = data.items;
		auto& commands = data.commands;

		if (items.empty())
			continue;

		commands.resize(items.size());

		using SharedLockType = IndirectDrawManager::SharedLockType;

		indirectManager->WithSharedLock(
			{ SharedLockType::Mesh, SharedLockType::Material },
			[&]()
			{
				std::for_each(std::execution::par_unseq, items.begin(), items.end(),
					[&](const SceneStaticRenderData::StaticMeshItem& item)-> void
					{
						size_t index = &item - items.data();

						auto& material = item.meshinfo.material;
						auto& sourceMesh = item.meshinfo.mesh;		// AABB 恒用 LOD0

						IndirectDrawCommand& command = commands[index];

						auto& geoData = geometryRenderData[startInedx + index];
						geoData.curTransform = item.transform;
						geoData.prevTransform = item.prevTransform;
						geoData.entityId = item.entityId;

						auto& aabb = worldAABBs[startInedx + index];
						aabb = sourceMesh->GetAABB();
						aabb.MakeTransform(item.transform);

						uint64_t materialIndex = 0;
						indirectManager->GetMaterialIndex_LockFree(*material, materialIndex);
						geoData.materialIndex = uint32_t(materialIndex);

						IndirectDrawMeta meta;
						if (!indirectManager->GetIndirectDrawMeta_LockFree(*item.DrawMesh(), meta))
						{
							command.instanceCount = 0;
						}
						else
						{
							command.indexCount = meta.indexCount;
							command.firstIndex = meta.firstIndex;
							command.vertexOffset = meta.vertexOffset;
							command.instanceCount = 1;
							command.firstInstance = startInedx + index;
						}
					});
			});

		startInedx += items.size();
	}
}

void PreCalculatePass::AnlysisIndirectCommands(RenderState& state, std::vector<TransAndMaterialIndex>& staticMesh_TransformAndMaterialIndices,
	std::vector<AABB>& worldAABBs, std::vector<GeometryRenderData>& geometryRenderData)
{
	auto indirectManager = IndirectDrawManager::Instance();

	auto& scene = state.objects.sceneStaticRenderData;

	auto& oneSideCommands = state.indirectCommands.staticMesh_OneSideCommand;
	auto& twoSideCommands = state.indirectCommands.staticMesh_TwoSideCommand;

	struct ProcessDatas {
		std::vector<SceneStaticRenderData::StaticMeshItem>& items;
		std::vector<IndirectDrawCommand>& commands;
	};
	std::vector<ProcessDatas> processDatas = {
		{ scene.opaqueOneSideItems, oneSideCommands },
		{ scene.opaqueTwoSideItems, twoSideCommands }
	};

	size_t totalCount = 0;
	for (auto& data : processDatas)
		totalCount += data.items.size();

	staticMesh_TransformAndMaterialIndices.resize(totalCount);
	worldAABBs.resize(totalCount);
	geometryRenderData.resize(totalCount);

	size_t startInedx = 0;

	for (auto& data : processDatas)
	{
		auto& items = data.items;
		auto& commands = data.commands;

		if (items.empty())
			continue;

		commands.resize(items.size());

		using SharedLockType = IndirectDrawManager::SharedLockType;

		indirectManager->WithSharedLock(
			{ SharedLockType::Mesh, SharedLockType::Material },
			[&]()
			{
				std::for_each(std::execution::par_unseq, items.begin(), items.end(),
					[&](const SceneStaticRenderData::StaticMeshItem& item)-> void
					{
						size_t index = &item - items.data();

						auto& material = item.meshinfo.material;
						auto& sourceMesh = item.meshinfo.mesh;	// 源 mesh（LOD0）：AABB 恒用它

						IndirectDrawCommand& command = commands[index];

						auto& data = staticMesh_TransformAndMaterialIndices[startInedx + index];
						data.model = item.transform;
						data.entityId = item.entityId;

						// 全局索引的 GeometryRenderData（含 prevTransform）：GeometryPass 直接绑这份全局 buffer
						// 消费，不再每帧 CPU 重建；下标是全局的（startInedx + index），不随每帧剔除结果重新编号
						auto& geoData = geometryRenderData[startInedx + index];
						geoData.curTransform = item.transform;
						geoData.prevTransform = item.prevTransform;
						geoData.entityId = item.entityId;

						// AABB 恒用 LOD0：简化会让包围盒往里缩一圈，用低模的包围盒剔除会在边界附近抖
						auto& aabb = worldAABBs[startInedx + index];
						aabb = sourceMesh->GetAABB();
						aabb.MakeTransform(data.model);

						indirectManager->GetMaterialIndex_LockFree(*material, data.materialIndex);

						// 绘制级几何 —— lodLevel 已在 UpdateLODLevels 里按 SSE 选好
						IndirectDrawMeta meta;
						if (!indirectManager->GetIndirectDrawMeta_LockFree(*item.DrawMesh(), meta))
						{
							command.instanceCount = 0;
						}
						else
						{
							command.indexCount = meta.indexCount;
							command.firstIndex = meta.firstIndex;
							command.vertexOffset = meta.vertexOffset;
							command.instanceCount = 1;
							command.firstInstance = startInedx + index;
						}
						geoData.materialIndex = uint32_t(data.materialIndex);
					});
			});

		startInedx += items.size();
	}
}

void PreCalculatePass::AnlysisFPIndirectCommands(
	const glm::mat4& firstPersonTransform,
	const glm::mat4& prevFirstPersonTransform,
	std::vector<SceneStaticRenderData::StaticMeshItem>& oneSideItems,
	std::vector<SceneStaticRenderData::StaticMeshItem>& twoSideItems,
	std::vector<IndirectDrawCommand>& oneSideCommands,
	std::vector<IndirectDrawCommand>& twoSideCommands,
	std::vector<GeometryRenderData>& geometryRenderData)
{
	auto indirectManager = IndirectDrawManager::Instance();

	struct ProcessDatas {
		std::vector<SceneStaticRenderData::StaticMeshItem>& items;
		std::vector<IndirectDrawCommand>& commands;
	};
	std::vector<ProcessDatas> processDatas = {
		{ oneSideItems, oneSideCommands },
		{ twoSideItems, twoSideCommands }
	};

	size_t totalCount = 0;
	for (auto& data : processDatas)
		totalCount += data.items.size();

	geometryRenderData.resize(totalCount);

	size_t startIndex = 0;
	for (auto& data : processDatas)
	{
		auto& items = data.items;
		auto& commands = data.commands;

		commands.resize(items.size());
		if (items.empty())
			continue;

		using SharedLockType = IndirectDrawManager::SharedLockType;
		indirectManager->WithSharedLock(
			{ SharedLockType::Mesh, SharedLockType::Material },
			[&]()
			{
				std::for_each(std::execution::par_unseq, items.begin(), items.end(),
					[&](const SceneStaticRenderData::StaticMeshItem& item) -> void
					{
						size_t index = &item - items.data();
						const size_t globalIndex = startIndex + index;
						auto& command = commands[index];
						command = IndirectDrawCommand{};

						auto& geoData = geometryRenderData[globalIndex];
						geoData.curTransform = firstPersonTransform * item.transform;
						geoData.prevTransform = prevFirstPersonTransform * item.prevTransform;
						geoData.entityId = item.entityId;

						uint64_t materialIndex = 0;
						if (indirectManager->GetMaterialIndex_LockFree(*item.meshinfo.material, materialIndex))
							geoData.materialIndex = uint32_t(materialIndex);

						IndirectDrawMeta meta;
						if (indirectManager->GetIndirectDrawMeta_LockFree(*item.DrawMesh(), meta))
						{
							command.indexCount = meta.indexCount;
							command.firstIndex = meta.firstIndex;
							command.vertexOffset = meta.vertexOffset;
							command.instanceCount = 1;
							command.firstInstance = uint32_t(globalIndex);
						}
					});
			});

		startIndex += items.size();
	}
}

void PreCalculatePass::FillShadowViewCommands(RenderState& state, ShadowViewDrawData& view)
{
	auto indirectManager = IndirectDrawManager::Instance();

	auto& scene = state.objects.sceneStaticRenderData;

	// lod 表按各自列表下标存。长度对不上说明这帧没选过级（比如级联 radius 还没
	// 算出来的首帧、或者被 Clear 掉的未启用立方体面），直接留空：消费端看到空命令就不画这张图。
	if (view.oneSideItemLodLevels.size() != scene.opaqueOneSideItems.size()
		|| view.twoSideItemLodLevels.size() != scene.opaqueTwoSideItems.size())
	{
		view.oneSide.clear();
		view.twoSide.clear();
		return;
	}

	struct Job {
		const std::vector<SceneStaticRenderData::StaticMeshItem>& items;
		const std::vector<uint8_t>& lodLevels;			// 和 items 一一对应
		const std::vector<IndirectDrawCommand>& main;	// 主视图命令，当模板用
		std::vector<IndirectDrawCommand>& dst;
	};

	Job jobs[2] = {
		{ scene.opaqueOneSideItems, view.oneSideItemLodLevels, state.indirectCommands.staticMesh_OneSideCommand, view.oneSide },
		{ scene.opaqueTwoSideItems, view.twoSideItemLodLevels, state.indirectCommands.staticMesh_TwoSideCommand, view.twoSide },
	};

	// 这里不再自己加锁：调用方（Execute）已经用一次读锁把所有 view 一起罩住了 —— 本函数只是
	// 内存拷贝 + 无锁查表，view 之间又互不重叠，没必要每个 view 各加解锁一次。
	for (Job& job : jobs)
	{
		// 主视图命令数必须和分组数一致，否则模板和下标对不上，宁可整份丢掉也不要错位
		if (job.main.size() != job.items.size())
		{
			job.dst.clear();
			continue;
		}

		job.dst.resize(job.items.size());

		// 内层串行：并行度放在 view 层（见 Execute 里的 par）。嵌套并行在 Parallel STL 里
		// 会退化成一个线程执行内层，等于白付一次派发的开销。
		for (size_t index = 0; index < job.items.size(); ++index)
		{

			// 整条照抄：instanceCount / firstInstance 必须原样保留 —— firstInstance 是
			// per-instance 数组下标，所有 shadow map 的命令靠它共用同一套
			// TransformAndMaterialIndices / WorldAABB
			IndirectDrawCommand& dst = job.dst[index];
			dst = job.main[index];

			if (dst.instanceCount == 0)
				continue;

			const auto& item = job.items[index];
			const uint8_t level = job.lodLevels[index];

			// 快路径：和主视图选的同一级，抄过来的几何字段本来就是对的
			if (level == item.lodLevel)
				continue;

			const auto& lod = item.meshinfo.meshLod;
			const std::shared_ptr<StaticMesh>& mesh = (level > 0 && lod)
				? lod->At(level)
				: item.meshinfo.mesh;

			IndirectDrawMeta meta;
			if (!mesh || !indirectManager->GetIndirectDrawMeta_LockFree(*mesh, meta))
			{
				// 这一级没注册（区间估计漏了，或这帧刚被选中）—— 宁可不画也不错画
				dst.instanceCount = 0;
				continue;
			}

			dst.indexCount = meta.indexCount;
			dst.firstIndex = meta.firstIndex;
			dst.vertexOffset = meta.vertexOffset;
		}
	}
}
