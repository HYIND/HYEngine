#pragma once

#include "glm/glm.hpp"
#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/SkinnedModel.h"
#include "VulkanRenderEngine/General/VKRenderContext.h"

namespace VKRenderObjectData
{
	struct RenderIndex {
		std::vector<size_t> oneSideIndex;
		std::vector<size_t> twoSideIndex;
	};

	struct Item
	{
		glm::mat4 transform;
		glm::mat4 prevTransform;
		std::shared_ptr<VKRenderContext::TransformHistory> transformHistory;
		uint32_t entityId = UINT32_MAX;		// 所属实体，见 ModelRenderData::entityId
	};

	struct SceneStaticRenderData
	{
		struct MeshItem :public Item
		{
			StaticMeshInfo meshinfo;
			uint8_t lodLevel = 0;		// 0 = 源 mesh；>0 为 SSE 选中的低模级

			// 本帧**所有 shadow view**（每级联 / 每立方体面 / 每张图）里该 item 用到的最细 / 最粗级。
			// 只服务于 SetupIndirectDrawData 的注册：阴影的级在 UpdateLODLevels 里就算完了，
			// 但那时间接绘制段还没建，所以只能按区间把可能用到的级都注册上。
			// 全 0 表示阴影侧没有用到低模。
			uint8_t shadowLodMin = 0;
			uint8_t shadowLodMax = 0;

			const std::shared_ptr<StaticMesh>& DrawMesh() const
			{
				return (lodLevel > 0 && meshinfo.meshLod)
					? meshinfo.meshLod->At(lodLevel)
					: meshinfo.mesh;
			}
		};

		std::vector<MeshItem> opaqueItems;
		std::vector<MeshItem> transparentItems;

		RenderIndex opaqueItems_renderIndex;
		RenderIndex opaqueItems_cullRenderIndex;

		RenderIndex transparentItems_renderIndex;
		std::vector<size_t> sorted_transparentItems_cullRenderIndex;
		RenderIndex oit_transparentItems_cullRenderIndex;

		std::vector<std::shared_ptr<BaseEffectProperties>> effectItems;
		std::vector<std::shared_ptr<const ParticleFrameData>> particleFrames;
	};

	struct SceneSkinnedRenderData
	{
		struct SkinnedMeshItem :public Item
		{
			SkinnedMeshInfo meshinfo;
			std::shared_ptr<VKRenderContext::BonePalette> palette;
			std::shared_ptr<VKRenderContext::SkinnedPoseHistory> poseHistory;
		};

		std::vector<SkinnedMeshItem> opaqueOneSideItems;
		std::vector<SkinnedMeshItem> opaqueTwoSideItems;
		// 半透明按正反面分组，和 opaqueOneSideItems/opaqueTwoSideItems 对称；
		// 替代原来单一的 transparentItems（不分组、固定 cull mode 的旧字段已移除）
		std::vector<SkinnedMeshItem> transparentOneSideItems;
		std::vector<SkinnedMeshItem> transparentTwoSideItems;
	};
}
