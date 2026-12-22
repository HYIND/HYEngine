#pragma once

#include "glm/glm.hpp"
#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/SkinnedModel.h"
#include "VulkanRenderEngine/General/VKRenderContext.h"

namespace VKRenderObjectData
{
	struct Item
	{
		glm::mat4 transform;
		glm::mat4 prevTransform;
		std::shared_ptr<VKRenderContext::TransformHistory> transformHistory;
		uint32_t entityId = UINT32_MAX;		// 所属实体，见 ModelRenderData::entityId
	};

	struct StaticMeshItemRef
	{
		uint32_t index = 0;
		bool twoSide = false;
	};

	struct SceneStaticRenderData
	{
		struct StaticMeshItem :public Item
		{
			StaticMeshInfo meshinfo;
			uint8_t lodLevel = 0;		// 0 = 源 mesh；>0 为 SSE 选中的低模级
			uint8_t shadowLodMin = 0;
			uint8_t shadowLodMax = 0;

			const std::shared_ptr<StaticMesh>& DrawMesh() const
			{
				return (lodLevel > 0 && meshinfo.meshLod)
					? meshinfo.meshLod->At(lodLevel)
					: meshinfo.mesh;
			}
		};

		std::vector<StaticMeshItem> opaqueOneSideItems;
		std::vector<StaticMeshItem> opaqueTwoSideItems;
		std::vector<StaticMeshItem> transparentOneSideItems;
		std::vector<StaticMeshItem> transparentTwoSideItems;

		// Sorted 半透明：HZB 视锥 + 遮挡剔除后的候选，元素指向上面两个 transparent*Items 之一
		std::vector<StaticMeshItemRef> sortedTransparentCullItems;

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
		std::vector<SkinnedMeshItem> transparentOneSideItems;
		std::vector<SkinnedMeshItem> transparentTwoSideItems;
	};
}
