#include "vkstdafx.h"
#include "VulkanRenderEngine/RenderPass/SkinnedPass.h"
#include "VulkanRenderEngine/GlobalConfig.h"
#include "SpinLock.h"
#include <iostream>

#include "VulkanRenderEngine/Base/Mesh.h"
#include "VulkanRenderEngine/Base/SkinnedMesh.h"

static_assert(sizeof(Vertex) == 80);
static_assert(offsetof(Vertex, Position) == 0);
static_assert(offsetof(Vertex, Normal) == 16);
static_assert(offsetof(Vertex, TexCoords) == 32);
static_assert(offsetof(Vertex, Tangent) == 48);
static_assert(offsetof(Vertex, Bitangent) == 64);
static_assert(sizeof(SkinnedData) == 64);
static_assert(sizeof(VKRenderContext::BoneMatrices) == 128);

using namespace VKRenderObjectData;

SkinnedPass::SkinnedPass(const std::string& skinnedComputeShaderPass)
{
	SkinningWorkgroupSize = GlobalConfig::Global_WorkSize_X * GlobalConfig::Global_WorkSize_Y;

	static_assert(sizeof(SkinningDispatch) == 24);
	ComputePipelineConfig config;
	config.computePath = skinnedComputeShaderPass;
	config.AddDefineMacro("MAX_BONE_INFLUENCE", GlobalConfig::Mesh_Max_Bone_Influence);
	config.AddDefineMacro("SKINNING_WORKGROUP_SIZE", SkinningWorkgroupSize);
	config
		.AddStorageBuffer(0)
		.AddStorageBuffer(1)
		.AddStorageBuffer(2)
		.AddStorageBuffer(3)
		.AddPushConstant(sizeof(SkinningDispatch));

	if (config.Validate())
		_skinningShader.Create(config);
}

SkinnedPass::~SkinnedPass()
{}

void SkinnedPass::Execute(RenderGraph::PassFrameCmdContext& cmdCtx, RenderGraph::FrameDataRegistry& registry, const RenderGraph::PassFrameContext& ctx, RenderState& state)
{
	auto cmd = cmdCtx.GetCmd();
	Execute(cmd, state);
	cmd->SubmitToQueue();
}

void SkinnedPass::Execute(const std::shared_ptr<VKWrapper::VKCommandBuffer> cmd, RenderState& state)
{
	if (!cmd) return;

	auto& skinnedRenderData = state.objects.sceneSkinnedRenderData;
	if (!_skinningShader.IsValid() || (skinnedRenderData.opaqueOneSideItems.empty() && skinnedRenderData.opaqueTwoSideItems.empty()
		&& skinnedRenderData.transparentOneSideItems.empty() && skinnedRenderData.transparentTwoSideItems.empty()
		&& skinnedRenderData.opaqueOneSideFPItems.empty() && skinnedRenderData.opaqueTwoSideFPItems.empty()
		&& skinnedRenderData.transparentOneSideFPItems.empty() && skinnedRenderData.transparentTwoSideFPItems.empty()))
	{
		state.indirectCommands.skinnedMesh_OneSideCommand.clear();
		state.indirectCommands.skinnedMesh_TwoSideCommand.clear();
		state.indirectCommands.transparentMesh_SkinnedOneSideCommand.clear();
		state.indirectCommands.transparentMesh_SkinnedTwoSideCommand.clear();
		state.indirectCommands.skinnedMesh_OneSideFPCommand.clear();
		state.indirectCommands.skinnedMesh_TwoSideFPCommand.clear();
		state.indirectCommands.transparentMesh_SkinnedOneSideFPCommand.clear();
		state.indirectCommands.transparentMesh_SkinnedTwoSideFPCommand.clear();
		if (state.curFrameSkinnedData)state.curFrameSkinnedData->poses.clear();
		state.indirectCommands.skinnedMesh_PaletteBuffer.reset();
		state.indirectCommands.ssbo_SkinnedMesh_TransformAndMaterialIndices.reset();
		state.indirectCommands.ssbo_SkinnedMesh_GeometryRenderData.reset();
		state.indirectCommands.ssbo_SkinnedMesh_MotionData.reset();
		return;
	}

	std::vector<IndirectDrawCommand> skinnedMesh_OneSideCommand;
	std::vector<IndirectDrawCommand> skinnedMesh_TwoSideCommand;
	std::vector<IndirectDrawCommand> transparentMesh_SkinnedOneSideCommand;
	std::vector<IndirectDrawCommand> transparentMesh_SkinnedTwoSideCommand;
	std::vector<IndirectDrawCommand> skinnedMesh_OneSideFPCommand;
	std::vector<IndirectDrawCommand> skinnedMesh_TwoSideFPCommand;
	std::vector<IndirectDrawCommand> transparentMesh_SkinnedOneSideFPCommand;
	std::vector<IndirectDrawCommand> transparentMesh_SkinnedTwoSideFPCommand;

	const glm::mat4 identity(1.0f);
	const glm::mat4& fpTransform = state.camera.firstPersonTransform;
	const glm::mat4& prevFpTransform = state.camera.prevFirstPersonTransform;

	using DataType = std::tuple<std::vector<SceneSkinnedRenderData::SkinnedMeshItem>&, std::vector<IndirectDrawCommand>&, const glm::mat4&, const glm::mat4&>;
	std::vector<DataType> data = {
		DataType{skinnedRenderData.opaqueOneSideItems, skinnedMesh_OneSideCommand, identity, identity },
		DataType{skinnedRenderData.opaqueTwoSideItems, skinnedMesh_TwoSideCommand, identity, identity },
		DataType{skinnedRenderData.transparentOneSideItems, transparentMesh_SkinnedOneSideCommand, identity, identity },
		DataType{skinnedRenderData.transparentTwoSideItems, transparentMesh_SkinnedTwoSideCommand, identity, identity },
		DataType{skinnedRenderData.opaqueOneSideFPItems, skinnedMesh_OneSideFPCommand, fpTransform, prevFpTransform },
		DataType{skinnedRenderData.opaqueTwoSideFPItems, skinnedMesh_TwoSideFPCommand, fpTransform, prevFpTransform },
		DataType{skinnedRenderData.transparentOneSideFPItems, transparentMesh_SkinnedOneSideFPCommand, fpTransform, prevFpTransform },
		DataType{skinnedRenderData.transparentTwoSideFPItems, transparentMesh_SkinnedTwoSideFPCommand, fpTransform, prevFpTransform }
	};

	std::vector<VKRenderContext::BoneMatrices> paletteMatrices;
	std::vector<SkinningDispatch> dispatches;
	std::vector<TransAndMaterialIndex> skinnedMesh_TransformAndMaterialIndices;
	std::vector<glm::mat4> skinnedMesh_PrevModels;
	std::vector<SkinnedMotionData> skinnedMotionDatas;
	uint32_t outputVertexOffset = 0;
	uint32_t commandStartOffset = 0;

	auto* frameHistory = state.curFrameSkinnedData.get();
	const auto* prevFrameHistory = state.preFrameSkinnedData ? state.preFrameSkinnedData.get() : nullptr;

	for (auto& [items, commands, modelTransform, prevModelTransform] : data)
	{
		commands = AnlysisSkinnedIndirectCommands(items, paletteMatrices, dispatches, skinnedMesh_TransformAndMaterialIndices,
			skinnedMesh_PrevModels, skinnedMotionDatas,
			commandStartOffset, outputVertexOffset, frameHistory, prevFrameHistory, modelTransform, prevModelTransform);
		commandStartOffset += commands.size();
	}

	auto indirectManager = IndirectDrawManager::Instance();
	auto vertexBuffer = std::make_shared<VertexBufferBlock>();
	vertexBuffer->SetSizeAsync(cmd, static_cast<uint64_t>(outputVertexOffset) * sizeof(Vertex), false);
	frameHistory->skinnedMesh_VertexBuffer = std::make_shared<SkinnedVertexBufferState>();
	frameHistory->skinnedMesh_VertexBuffer->buffer = vertexBuffer;

	auto& skinnedMesh_PaletteBuffer = state.indirectCommands.skinnedMesh_PaletteBuffer;
	skinnedMesh_PaletteBuffer = std::make_shared<StorageBlock>();
	if (!paletteMatrices.empty())
	{
		skinnedMesh_PaletteBuffer->WriteDataAsync(cmd, paletteMatrices.data(), paletteMatrices.size() * sizeof(VKRenderContext::BoneMatrices));
		skinnedMesh_PaletteBuffer->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::StorageRead);
	}

	auto& ssbo_SkinnedMesh_TransformAndMaterialIndices = state.indirectCommands.ssbo_SkinnedMesh_TransformAndMaterialIndices;
	if (!ssbo_SkinnedMesh_TransformAndMaterialIndices)
		ssbo_SkinnedMesh_TransformAndMaterialIndices = std::make_shared<StorageBlock>();
	if (!skinnedMesh_TransformAndMaterialIndices.empty())
	{
		ssbo_SkinnedMesh_TransformAndMaterialIndices->WriteDataAsync(cmd, skinnedMesh_TransformAndMaterialIndices.data(), skinnedMesh_TransformAndMaterialIndices.size() * sizeof(TransAndMaterialIndex));
		ssbo_SkinnedMesh_TransformAndMaterialIndices->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::StorageRead);
	}

	auto& ssbo_SkinnedMesh_GeometryRenderData = state.indirectCommands.ssbo_SkinnedMesh_GeometryRenderData;
	ssbo_SkinnedMesh_GeometryRenderData = std::make_shared<StorageBlock>();
	if (!skinnedMesh_TransformAndMaterialIndices.empty())
	{
		std::vector<GeometryRenderData> geometryRenderData(skinnedMesh_TransformAndMaterialIndices.size());
		for (size_t i = 0; i < skinnedMesh_TransformAndMaterialIndices.size(); ++i)
		{
			const auto& source = skinnedMesh_TransformAndMaterialIndices[i];
			geometryRenderData[i].curTransform = source.model;
			geometryRenderData[i].prevTransform = skinnedMesh_PrevModels[i];
			geometryRenderData[i].materialIndex = source.materialIndex;
			geometryRenderData[i].entityId = source.entityId;
		}
		ssbo_SkinnedMesh_GeometryRenderData->WriteDataAsync(cmd, geometryRenderData.data(), geometryRenderData.size() * sizeof(GeometryRenderData));
		ssbo_SkinnedMesh_GeometryRenderData->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::StorageRead);
	}

	auto& ssbo_SkinnedMesh_MotionData = state.indirectCommands.ssbo_SkinnedMesh_MotionData;
	ssbo_SkinnedMesh_MotionData = std::make_shared<StorageBlock>();
	if (!skinnedMotionDatas.empty())
	{
		ssbo_SkinnedMesh_MotionData->WriteDataAsync(cmd, skinnedMotionDatas.data(), skinnedMotionDatas.size() * sizeof(SkinnedMotionData));
		ssbo_SkinnedMesh_MotionData->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::StorageRead);
	}

	if (!dispatches.empty() && _skinningShader.IsValid())
	{
		auto sourceVertices = indirectManager->GetVertexBlock();
		auto sourceSkinnedData = indirectManager->GetSkinnedVertexBlock();
		sourceVertices->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::StorageRead);
		sourceSkinnedData->Barrier(cmd, BufferUsage::TransferWrite, BufferUsage::StorageRead);

		ComputeBindingRecord binding;
		binding.SetStorageBlock(sourceVertices, 0);
		binding.SetStorageBlock(sourceSkinnedData, 1);
		binding.SetStorageBlock(state.indirectCommands.skinnedMesh_PaletteBuffer, 2);
		binding.SetStorageBlock(vertexBuffer, 3);
		_skinningShader.Bind(cmd, binding);

		for (const auto& dispatch : dispatches)
		{
			_skinningShader.SetPushConstants(cmd, &dispatch, sizeof(dispatch));
			cmd->dispatch((dispatch.vertexCount + SkinningWorkgroupSize - 1) / SkinningWorkgroupSize, 1, 1);
		}
	}

	state.indirectCommands.skinnedMesh_OneSideCommand = std::move(skinnedMesh_OneSideCommand);
	state.indirectCommands.skinnedMesh_TwoSideCommand = std::move(skinnedMesh_TwoSideCommand);
	state.indirectCommands.transparentMesh_SkinnedOneSideCommand = std::move(transparentMesh_SkinnedOneSideCommand);
	state.indirectCommands.transparentMesh_SkinnedTwoSideCommand = std::move(transparentMesh_SkinnedTwoSideCommand);
	state.indirectCommands.skinnedMesh_OneSideFPCommand = std::move(skinnedMesh_OneSideFPCommand);
	state.indirectCommands.skinnedMesh_TwoSideFPCommand = std::move(skinnedMesh_TwoSideFPCommand);
	state.indirectCommands.transparentMesh_SkinnedOneSideFPCommand = std::move(transparentMesh_SkinnedOneSideFPCommand);
	state.indirectCommands.transparentMesh_SkinnedTwoSideFPCommand = std::move(transparentMesh_SkinnedTwoSideFPCommand);
}

std::vector<IndirectDrawCommand> SkinnedPass::AnlysisSkinnedIndirectCommands(
	const std::vector<VKRenderObjectData::SceneSkinnedRenderData::SkinnedMeshItem>& items,
	std::vector<VKRenderContext::BoneMatrices>& paletteMatrices,
	std::vector<SkinningDispatch>& dispatches,
	std::vector<TransAndMaterialIndex>& skinnedMesh_TransformAndMaterialIndices,
	std::vector<glm::mat4>& prevModels,
	std::vector<SkinnedMotionData>& motionDatas,
	uint32_t commandStartOffset,
	uint32_t& outputVertexOffset,
	FrameHistoryData* frameHistory,
	const FrameHistoryData* prevFrameHistory,
	const glm::mat4& modelTransform,
	const glm::mat4& prevModelTransform
)
{
	auto indirectManager = IndirectDrawManager::Instance();
	std::vector<IndirectDrawCommand> commands(items.size());
	skinnedMesh_TransformAndMaterialIndices.resize(commandStartOffset + items.size());
	prevModels.resize(commandStartOffset + items.size());
	motionDatas.resize(commandStartOffset + items.size());

	SpinLock mutex;

	using SharedLockType = IndirectDrawManager::SharedLockType;
	indirectManager->WithSharedLock(
		{ SharedLockType::Mesh, SharedLockType::Material, SharedLockType::Skinned },
		[&]()
		{
			std::for_each(std::execution::par_unseq,
				std::views::enumerate(items).begin(),
				std::views::enumerate(items).end(),
				[&](const auto& pair) {
					const auto& [itemIndex, item] = pair;

					const uint32_t transformIndex = commandStartOffset + static_cast<uint32_t>(itemIndex);

					auto& command = commands[itemIndex];
					command.indexCount = 0;
					command.instanceCount = 0;
					command.firstIndex = 0;
					command.vertexOffset = 0;
					command.firstInstance = transformIndex;

					auto& transformAndMaterial = skinnedMesh_TransformAndMaterialIndices[transformIndex];
					transformAndMaterial.model = modelTransform * item.transform;
					transformAndMaterial.materialIndex = 0;
					transformAndMaterial.entityId = item.entityId;
					prevModels[transformIndex] = prevModelTransform * item.prevTransform;

					const auto& mesh = item.meshinfo.mesh;
					const auto& material = item.meshinfo.material;
					if (!mesh || !material)
						return;

					indirectManager->GetMaterialIndex_LockFree(*material, transformAndMaterial.materialIndex);

					IndirectDrawMeta meta;
					uint32_t skinnedDataIndex = 0;
					if (!indirectManager->GetIndirectDrawMeta_LockFree(*mesh, meta) ||
						!indirectManager->GetSkinnedIndex_LockFree(*mesh, skinnedDataIndex))
						return;

					const size_t paletteSize = item.palette ? item.palette->matrices.size() : 0;
					const uint32_t meshVertexCount = mesh->GetVertices().size();
					if (meshVertexCount == 0
						|| meshVertexCount != mesh->GetSkinnedData().size()
						|| meta.vertexOffset < 0
						)
						return;

					command.indexCount = meta.indexCount;
					command.firstIndex = meta.firstIndex;
					command.instanceCount = 1;

					const uint32_t paletteCount = static_cast<uint32_t>(paletteSize);
					if (paletteCount > 0)
					{
						LockGuard guard(mutex);
						command.vertexOffset = static_cast<int32_t>(outputVertexOffset);

						const uint32_t paletteOffset = static_cast<uint32_t>(paletteMatrices.size());
						paletteMatrices.append_range(item.palette->matrices);

						dispatches.push_back(SkinningDispatch{
							.vertexCount = meshVertexCount,
							.sourceVertexOffset = static_cast<uint32_t>(meta.vertexOffset),
							.skinnedDataOffset = skinnedDataIndex,
							.paletteOffset = paletteOffset,
							.paletteCount = paletteCount,
							.outputVertexOffset = outputVertexOffset
							});

						const std::string meshKey = mesh->GetUUID();
						const VKRenderContext::SkinnedPoseHistory* poseKey = item.poseHistory.get();

						if (frameHistory && poseKey)
						{
							auto& poseInfo = frameHistory->poses[poseKey];
							poseInfo.globalTransformCount = paletteCount;
							poseInfo.meshes[meshKey] = FrameHistoryData::SkinnedMeshRange{ outputVertexOffset, meshVertexCount };
						}

						auto& motion = motionDatas[transformIndex];
						motion.vertexOffset = outputVertexOffset;
						motion.vertexCount = meshVertexCount;

						if (prevFrameHistory && prevFrameHistory->skinnedMesh_VertexBuffer
							&& prevFrameHistory->skinnedMesh_VertexBuffer->buffer && poseKey)
						{
							auto poseIt = prevFrameHistory->poses.find(poseKey);
							if (poseIt != prevFrameHistory->poses.end() && poseIt->second.globalTransformCount == paletteCount)
							{
								auto meshIt = poseIt->second.meshes.find(meshKey);
								if (meshIt != poseIt->second.meshes.end() && meshIt->second.vertexCount == meshVertexCount)
								{
									motion.enabled = 1;
									motion.prevVertexOffset = meshIt->second.vertexStart;
								}
							}
						}

						outputVertexOffset += meshVertexCount;
					}
				});
		});

	return commands;
}
