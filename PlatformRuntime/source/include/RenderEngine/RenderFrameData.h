#pragma once

#include "EngineExport.h"
#include <vector>
#include <variant>
#include "glm/glm.hpp"
#include "VulkanRenderEngine/General/VKRenderContext.h"
#include "VulkanRenderEngine/General/VKRenderContext2D.h"
#include "VulkanRenderEngine/Base/TextureCube.h"
#include "VulkanRenderEngine/General/DDGIVolumeDesc.h"
#include "UI/UiTypes.h"
#include "Render/Image2DSource.h"
#include "CommonData/RenderOverlay.h"

namespace Render
{
	struct HY_ENGINE_API Render3DFrameData
	{
		std::vector<std::shared_ptr<VKRenderContext::RenderContext>> Scene3D_Contexts;

		std::shared_ptr<TextureCube> skybox;

		// 场景里启用的 DDGIVolumeComponent
		std::vector<DDGIVolumeDesc> ddgiVolumes;

		// 全部给默认值：没有相机写入的帧也得是一台合法相机（glm 默认构造不初始化）
		glm::mat4 projection = glm::mat4(1.0f);
		glm::mat4 view = glm::mat4(1.0f);
		glm::vec3 position = glm::vec3(0.0f);
		glm::vec3 direction = glm::vec3(0.0f, 0.0f, -1.0f);
		glm::vec3 directionUp = glm::vec3(0.0f, 1.0f, 0.0f);
		glm::vec3 directionRight = glm::vec3(1.0f, 0.0f, 0.0f);
		float nearPlane = 0.1f;
		float farPlane = 500.f;
		float fov = 80.f;

		// 第一人称叠加层：世界相机仍用上面的 fov / projection；overlayTarget 含 FirstPersonView 的图元按这两个参数变形
		float firstPersonFov = 0.0f;	// <= 0 表示与 fov 相同
		float firstPersonScale = 1.0f;	// 拉近系数，(0,1]，1 = 不拉近
		RenderOverlay enableOverlay = RenderOverlayDef::AllViews;

		void reset();
	};

	using Render2DFrameData = VKRenderContext::Render2DFrame;

	// 场景一帧的渲染数据：3D 和 2D 放在同一个三缓冲里，一次提交、一次取走，保证两者来自同一个逻辑帧。
	// UI 不在这里：UI 在宿主线程上画、要用最新的数据，单独走 RendererUI 的三缓冲。
	struct HY_ENGINE_API RenderSceneFrameData
	{
		uint64_t sceneGeneration = 0;
		std::shared_ptr<Render3DFrameData> scene3D = std::make_shared<Render3DFrameData>();
		std::shared_ptr<Render2DFrameData> scene2D = std::make_shared<Render2DFrameData>();

		void reset()
		{
			sceneGeneration = 0;
			if (scene3D)
				scene3D->reset();
			if (scene2D)
				scene2D->reset();
		}
	};

	// UI 这一帧要画的东西：由 RenderSystem 从 UIViewRuntime 收集，按 layer 排好序。
	struct HY_ENGINE_API RenderUIFrameData
	{
		struct View
		{
			std::shared_ptr<UI::ParseResult> document;      // 解析好的 UI 文档（含每节点有效样式），共享只读
			std::shared_ptr<UI::UiInstanceState> instance;  // 该实例自己的运行时状态（开关/滑块等）
			std::shared_ptr<const Render2D::UIImageTable> images;	// 文档里图像引用的解析结果（Sprite / Texture / 动图）
			int layer = 0;                                  // 大的后画
			bool interactionEnabled = true;                 // false 时只绘制，不向消息总线发送交互事件
		};

		uint64_t sceneGeneration = 0;
		std::vector<View> views;

		void reset();
	};
}
