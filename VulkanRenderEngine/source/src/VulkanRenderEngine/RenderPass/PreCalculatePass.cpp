#include "vkstdafx.h"
#include "VulkanRenderEngine/RenderPass/PreCalculatePass.h"
#include "VulkanRenderEngine/GlobalConfig.h"
#include "SpinLock.h"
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
}


void PreCalculatePass::AnlysisIndirectCommands(RenderState& state, std::vector<TransAndMaterialIndex>& staticMesh_TransformAndMaterialIndices,
	std::vector<AABB>& worldAABBs, std::vector<GeometryRenderData>& geometryRenderData)
{
	auto indirectManager = IndirectDrawManager::Instance();

	auto& items = state.objects.sceneStaticRenderData.opaqueItems;
	auto& renderIndex = state.objects.sceneStaticRenderData.opaqueItems_renderIndex;

	auto& oneSideCommands = state.indirectCommands.staticMesh_OneSideCommand;
	auto& twoSideCommands = state.indirectCommands.staticMesh_TwoSideCommand;

	if (renderIndex.oneSideIndex.empty() && renderIndex.twoSideIndex.empty() && !items.empty())
	{
		renderIndex.oneSideIndex.resize(items.size());
		std::iota(renderIndex.oneSideIndex.begin(), renderIndex.oneSideIndex.end(), 0);
	}

	struct ProcessDatas {
		std::vector<size_t>& sideIndex;
		std::vector<IndirectDrawCommand>& commands;
	};
	std::vector<ProcessDatas> processDatas = {
		{ renderIndex.oneSideIndex,oneSideCommands},
		{ renderIndex.twoSideIndex,twoSideCommands}
	};

	size_t startInedx = 0;

	staticMesh_TransformAndMaterialIndices.resize(renderIndex.oneSideIndex.size() + renderIndex.twoSideIndex.size());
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
						auto& mesh = item.meshinfo.mesh;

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

						auto& aabb = worldAABBs[startInedx + index];
						aabb = mesh->GetAABB();
						aabb.MakeTransform(data.model);

						indirectManager->GetMaterialIndex_LockFree(*material, data.materialIndex);

						IndirectDrawMeta meta;
						if (!indirectManager->GetIndirectDrawMeta_LockFree(*mesh, meta))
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

		startInedx += sideIndex.size();
	}
}
