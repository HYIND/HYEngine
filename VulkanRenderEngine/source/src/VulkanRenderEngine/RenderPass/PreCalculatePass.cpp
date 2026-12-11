#include "vkstdafx.h"
#include "VulkanRenderEngine/RenderPass/PreCalculatePass.h"
#include "VulkanRenderEngine/GlobalConfig.h"
#include "SpinLock.h"
#include <algorithm>
#include <atomic>
#include <limits>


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
	}
}

void PreCalculatePass::AnlysisTransparentIndirectCommands(RenderState& state, std::vector<AABB>& worldAABBs, std::vector<GeometryRenderData>& geometryRenderData)
{
	auto indirectManager = IndirectDrawManager::Instance();

	auto& items = state.objects.sceneStaticRenderData.transparentItems;
	auto& renderIndex = state.objects.sceneStaticRenderData.transparentItems_renderIndex;

	auto& oneSideCommands = state.indirectCommands.transparentMesh_OneSideCommand;
	auto& twoSideCommands = state.indirectCommands.transparentMesh_TwoSideCommand;

	// 懒建分组：和 opaqueItems_renderIndex 的懒建逻辑一致，首次（或 items 结构变化后）按材质
	// GetTwoSided() 分到 oneSide/twoSide；非首次调用保留已有分组（items 下标不变时分组天然稳定）
	if (renderIndex.oneSideIndex.empty() && renderIndex.twoSideIndex.empty() && !items.empty())
	{
		for (size_t i = 0; i < items.size(); i++)
		{
			if (items[i].meshinfo.material && items[i].meshinfo.material->GetTwoSided())
				renderIndex.twoSideIndex.push_back(i);
			else
				renderIndex.oneSideIndex.push_back(i);
		}
	}

	struct ProcessDatas {
		std::vector<size_t>& sideIndex;
		std::vector<IndirectDrawCommand>& commands;
	};
	std::vector<ProcessDatas> processDatas = {
		{ renderIndex.oneSideIndex, oneSideCommands },
		{ renderIndex.twoSideIndex, twoSideCommands }
	};

	size_t startInedx = 0;

	worldAABBs.resize(renderIndex.oneSideIndex.size() + renderIndex.twoSideIndex.size());
	geometryRenderData.resize(renderIndex.oneSideIndex.size() + renderIndex.twoSideIndex.size());

	for (auto& data : processDatas)
	{
		auto& sideIndex = data.sideIndex;
		auto& commands = data.commands;

		if (sideIndex.empty())
			continue;

		commands.resize(sideIndex.size());

		using SharedLockType = IndirectDrawManager::SharedLockType;

		indirectManager->WithSharedLock(
			{ SharedLockType::Mesh, SharedLockType::Material },
			[&]()
			{
				std::for_each(std::execution::par_unseq, sideIndex.begin(), sideIndex.end(),
					[&](const size_t& meshIndex)-> void
					{
						size_t index = &meshIndex - sideIndex.data();

						auto& item = items[meshIndex];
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

		startInedx += sideIndex.size();
	}
}


void PreCalculatePass::AnlysisIndirectCommands(RenderState& state, std::vector<TransAndMaterialIndex>& staticMesh_TransformAndMaterialIndices,
	std::vector<AABB>& worldAABBs, std::vector<GeometryRenderData>& geometryRenderData)
{
	auto indirectManager = IndirectDrawManager::Instance();

	auto& items = state.objects.sceneStaticRenderData.opaqueItems;
	auto& renderIndex = state.objects.sceneStaticRenderData.opaqueItems_renderIndex;

	auto& oneSideCommands = state.indirectCommands.staticMesh_OneSideCommand;
	auto& twoSideCommands = state.indirectCommands.staticMesh_TwoSideCommand;
	// 阴影用的 LOD0 版本：和上面两份一一对应（同长度、同顺序、同 firstInstance）
	auto& oneSideCommandsLOD0 = state.indirectCommands.staticMesh_OneSideCommand_LOD0;
	auto& twoSideCommandsLOD0 = state.indirectCommands.staticMesh_TwoSideCommand_LOD0;

	oneSideCommandsLOD0.clear();
	twoSideCommandsLOD0.clear();

	// 本帧是否真的有人用到低模。为假时最后把两份 LOD0 命令清空，阴影端回落主视图命令
	std::atomic<bool> lodUsed{ false };

	if (renderIndex.oneSideIndex.empty() && renderIndex.twoSideIndex.empty() && !items.empty())
	{
		renderIndex.oneSideIndex.resize(items.size());
		std::iota(renderIndex.oneSideIndex.begin(), renderIndex.oneSideIndex.end(), 0);
	}

	struct ProcessDatas {
		std::vector<size_t>& sideIndex;
		std::vector<IndirectDrawCommand>& commands;
		std::vector<IndirectDrawCommand>& commandsLOD0;
	};
	std::vector<ProcessDatas> processDatas = {
		{ renderIndex.oneSideIndex, oneSideCommands, oneSideCommandsLOD0},
		{ renderIndex.twoSideIndex, twoSideCommands, twoSideCommandsLOD0}
	};

	size_t startInedx = 0;

	staticMesh_TransformAndMaterialIndices.resize(renderIndex.oneSideIndex.size() + renderIndex.twoSideIndex.size());
	worldAABBs.resize(renderIndex.oneSideIndex.size() + renderIndex.twoSideIndex.size());
	geometryRenderData.resize(renderIndex.oneSideIndex.size() + renderIndex.twoSideIndex.size());

	for (auto& data : processDatas)
	{
		auto& sideIndex = data.sideIndex;
		auto& commands = data.commands;
		auto& commandsLOD0 = data.commandsLOD0;

		if (sideIndex.empty())
			continue;

		commands.resize(sideIndex.size());
		commandsLOD0.resize(sideIndex.size());

		using SharedLockType = IndirectDrawManager::SharedLockType;

		indirectManager->WithSharedLock(
			{ SharedLockType::Mesh, SharedLockType::Material },
			[&]()
			{
				std::for_each(std::execution::par_unseq, sideIndex.begin(), sideIndex.end(),
					[&](const size_t& meshIndex)-> void
					{
						size_t index = &meshIndex - sideIndex.data();

						auto& item = items[meshIndex];
						auto& material = item.meshinfo.material;
						auto& sourceMesh = item.meshinfo.mesh;	// 源 mesh（LOD0）：AABB 与阴影命令都用它

						IndirectDrawCommand& command = commands[index];
						IndirectDrawCommand& commandLOD0 = commandsLOD0[index];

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

						// 阴影用 LOD0 命令：默认与主视图命令完全相同（包括 instanceCount=0 的失败情况），
						// 真选了低模时只替换三个几何字段。firstInstance 必须保持同一个值 —— 它指向
						// per-instance 数组下标，两个命令数组靠这一点共用 TransformAndMaterialIndices / WorldAABB
						commandLOD0 = command;
						if (item.lodLevel > 0 && command.instanceCount > 0)
						{
							IndirectDrawMeta meta0;
							if (indirectManager->GetIndirectDrawMeta_LockFree(*sourceMesh, meta0))
							{
								commandLOD0.indexCount = meta0.indexCount;
								commandLOD0.firstIndex = meta0.firstIndex;
								commandLOD0.vertexOffset = meta0.vertexOffset;

								if (!lodUsed.load(std::memory_order_relaxed))
									lodUsed.store(true, std::memory_order_relaxed);
							}
						}
					});
			});

		startInedx += sideIndex.size();
	}

	// 没人用低模（或低模 meta 全都没取到）时不要留两份完全等价的大数组：
	// 清空后阴影端会回落到主视图命令，两者内容一致
	if (!lodUsed.load(std::memory_order_relaxed))
	{
		oneSideCommandsLOD0.clear();
		twoSideCommandsLOD0.clear();
	}
}
