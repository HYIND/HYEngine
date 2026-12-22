#pragma once

#include "vkstdafx.h"

#include "VulkanRenderEngine/Base/Light.h"
#include "VulkanRenderEngine/Base/Animator.h"
#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/SkinnedModel.h"
#include "VulkanRenderEngine/Base/Effect.h"
#include "VulkanRenderEngine/Base/Particle.h"
#include "Helper/TripleBuffer.h"
#include "CommonData/RenderOverlay.h"

namespace VKRenderContext
{

	struct TransformHistory
	{
		glm::mat4 prevTransform{ 1.0f };
		bool valid = false;
		uint32_t committedFrame = 0xFFFFFFFFu;
	};

	struct BaseRenderData
	{
	};

	struct ModelRenderData :public BaseRenderData
	{
		glm::mat4 transform;
		std::shared_ptr<TransformHistory> transformHistory;
		uint32_t entityId = UINT32_MAX;	// 所属实体（编辑器：写进实体 ID 缓冲，做拾取 / 选中显示）
		RenderOverlay overlayTarget = RenderOverlayDef::SceneView;
	};

	struct BaseLightData :public BaseRenderData
	{
		bool renderCube;
		uint32_t entityId = UINT32_MAX;	// 所属实体（编辑器调试用：只对选中的灯显示阴影调试）
	};

	struct EffectRenderData :public BaseRenderData
	{
		std::shared_ptr<BaseEffectProperties> properties;
	};

	// 粒子系统一帧的全部粒子（一个 RenderContext 带过去，不再每个粒子一份）
	struct ParticleBatchRenderData :public BaseRenderData
	{
		std::shared_ptr<const ParticleFrameData> frame;
	};

	struct StaticModelRenderData :public ModelRenderData
	{
		std::shared_ptr<StaticModel> model;
	};

	struct BoneMatrices
	{
		glm::mat4 matrices;
		glm::mat4 normalMatrices;
	};

	struct BonePalette
	{
		std::vector<BoneMatrices> matrices;
	};

	// 蒙皮重投影的身份标记：不存任何数据，只用来在相邻两帧之间认出「同一个实体」。
	// 帧与帧之间的差异（骨架节点数、顶点区间）都存在 FrameHistoryData 里，按这个指针索引。
	struct SkinnedPoseHistory
	{
	};

	struct SkinnedModelRenderData :public ModelRenderData
	{
		std::shared_ptr<SkinnedModel> model;
		std::vector<std::shared_ptr<BonePalette>> palettes;
		std::shared_ptr<SkinnedPoseHistory> poseHistory;
	};

	struct DirLightRenderData :public BaseLightData
	{
		std::shared_ptr<DirLight> light;
	};

	struct PointLightRenderData :public BaseLightData
	{
		std::shared_ptr<PointLight> light;
	};

	struct SpotLightRenderData :public BaseLightData
	{
		std::shared_ptr<SpotLight> light;
	};

	struct AreaLightRenderData :public BaseLightData
	{
		std::shared_ptr<AreaLight> light;
	};

	enum class RenderContextType
	{
		StaticModel,
		SkinnedModel,
		DirLight,
		PointLight,
		SpotLight,
		AreaLight,
		Effect,
		ParticleBatch	// ParticleBatchRenderData
	};

	struct RenderContext
	{
		RenderContextType type;
		std::shared_ptr<BaseRenderData> data;
	};
}