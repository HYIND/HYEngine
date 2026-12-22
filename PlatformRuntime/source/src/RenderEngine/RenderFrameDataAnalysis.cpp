#include "RenderEngine/RenderFrameDataAnalysis.h"

namespace Render
{
	using namespace VKRenderContext;
	using namespace VKRenderObjectData;

	void RenderFrameDataAnalysisHelp::AnalysisRenderFrameData(std::shared_ptr<Render3DFrameData>& framedata, RenderState& state)
	{
		auto& contexts = framedata->Scene3D_Contexts;

		auto& dirLightInfos = state.lights.dirLightInfos;
		auto& pointLightInfos = state.lights.pointLightInfos;;
		auto& spotLightInfos = state.lights.spotLightInfos;
		auto& areaLightInfos = state.lights.areaLightInfos;


		for (auto& context : contexts)
		{
			if (!context || !context->data)
				continue;

			switch (context->type)
			{
			case RenderContextType::StaticModel:
			{
				ProcessStaticModel(
					state.objects.sceneStaticRenderData,
					std::static_pointer_cast<StaticModelRenderData>(context->data),
					state.camera.enableOverlay
				);
				break;
			}
			case RenderContextType::SkinnedModel:
			{
				ProcessSkinnedModel(
					state.objects.sceneSkinnedRenderData,
					std::static_pointer_cast<SkinnedModelRenderData>(context->data),
					state.camera.enableOverlay
				);
				break;
			}
			case RenderContextType::DirLight:
			{
				auto ptr = std::static_pointer_cast<DirLightRenderData>(context->data);
				if (ptr && ptr->light)
				{
					auto info = std::make_shared<DirLightInfo>();
					info->light = ptr->light;
					info->renderCube = ptr->renderCube;
					info->entityId = ptr->entityId;
					dirLightInfos.push_back(std::move(info));
				}
				break;
			}
			case RenderContextType::PointLight:
			{
				auto ptr = std::static_pointer_cast<PointLightRenderData>(context->data);
				if (ptr && ptr->light)
				{
					auto info = std::make_shared<PointLightInfo>();
					info->light = ptr->light;
					info->renderCube = ptr->renderCube;
					pointLightInfos.push_back(std::move(info));
				}
				break;
			}
			case RenderContextType::SpotLight:
			{
				auto ptr = std::static_pointer_cast<SpotLightRenderData>(context->data);
				if (ptr && ptr->light)
				{
					auto info = std::make_shared<SpotLightInfo>();
					info->light = ptr->light;
					info->renderCube = ptr->renderCube;
					spotLightInfos.push_back(std::move(info));
				}
				break;
			}
			case RenderContextType::AreaLight:
			{
				auto ptr = std::static_pointer_cast<AreaLightRenderData>(context->data);
				if (ptr && ptr->light)
				{
					auto info = std::make_shared<AreaLightInfo>();
					info->light = ptr->light;
					info->renderCube = ptr->renderCube;
					areaLightInfos.push_back(std::move(info));
				}
				break;
			}
			case RenderContextType::Effect:
			{
				auto ptr = std::static_pointer_cast<EffectRenderData>(context->data);
				if (ptr && ptr->properties)
					state.objects.sceneStaticRenderData.effectItems.push_back(ptr->properties);
				break;
			}
			case RenderContextType::ParticleBatch:
			{
				auto ptr = std::static_pointer_cast<ParticleBatchRenderData>(context->data);
				if (ptr && ptr->frame && !ptr->frame->batches.empty())
					state.objects.sceneStaticRenderData.particleFrames.push_back(ptr->frame);
				break;
			}
			default:
				break;
			}
		}

		if (framedata->skybox)
			state.skyboxParams.skyCube = framedata->skybox;

		state.ddgi.volumes = framedata->ddgiVolumes;
	}

	void RenderFrameDataAnalysisHelp::ProcessStaticModel(
		SceneStaticRenderData& renderData,
		const std::shared_ptr<StaticModelRenderData>& data,
		RenderOverlay enableOverlay
	)
	{
		using MeshItem = SceneStaticRenderData::StaticMeshItem;

		if (!data || !data->model)
			return;

		// overlayTarget 决定进普通视图还是第一人称叠加层（可同时命中，进两份列表）；
		// 相机 enableOverlay 关掉的层直接不产出，等价于该层不画
		const RenderOverlay target = data->overlayTarget & enableOverlay;
		if (target == 0)
			return;

		auto& transform = data->transform;
		auto transformHistory = data->transformHistory;

		for (auto& info : data->model->GetMeshInfos())
		{
			if (!info.mesh || !info.material)
				continue;

			float opacity = info.material->GetOpacity();
			AlphaMode mode = info.material->GetAlphaMode();
			if (opacity <= 0.f || (mode == AlphaMode::Mask && opacity < info.material->GetMaskThreshold()))
				continue;

			MeshItem item;
			item.transform = transform;
			item.prevTransform = transform;
			item.transformHistory = transformHistory;
			item.entityId = data->entityId;
			item.meshinfo = info;

			const bool twoSided = info.material->GetTwoSided();
			const bool isTransprant = (mode == AlphaMode::Blend);

			auto pushToLists = [&](bool firstPerson)
			{
				std::vector<MeshItem>* list = nullptr;
				if (isTransprant)
					list = twoSided
						? (firstPerson ? &renderData.transparentTwoSideFPItems : &renderData.transparentTwoSideItems)
						: (firstPerson ? &renderData.transparentOneSideFPItems : &renderData.transparentOneSideItems);
				else
					list = twoSided
						? (firstPerson ? &renderData.opaqueTwoSideFPItems : &renderData.opaqueTwoSideItems)
						: (firstPerson ? &renderData.opaqueOneSideFPItems : &renderData.opaqueOneSideItems);
				list->push_back(item);
			};

			if ((target & RenderOverlayDef::SceneView) != 0)
				pushToLists(false);
			if ((target & RenderOverlayDef::FirstPersonView) != 0)
				pushToLists(true);
		}

	}

	void RenderFrameDataAnalysisHelp::ProcessSkinnedModel(
		SceneSkinnedRenderData& renderData,
		const std::shared_ptr<SkinnedModelRenderData>& data,
		RenderOverlay enableOverlay
	)
	{
		using SkinnedMeshItem = SceneSkinnedRenderData::SkinnedMeshItem;

		if (!data || !data->model)
			return;

		const RenderOverlay target = data->overlayTarget & enableOverlay;
		if (target == 0)
			return;

		auto& transform = data->transform;
		auto transformHistory = data->transformHistory;

		auto& meshInfos = data->model->GetMeshInfos();
		for (std::size_t meshIndex = 0; meshIndex < meshInfos.size(); ++meshIndex)
		{
			auto& info = meshInfos[meshIndex];

			if (!info.mesh || !info.material)
				continue;

			float opacity = info.material->GetOpacity();
			AlphaMode mode = info.material->GetAlphaMode();
			if (opacity <= 0.f || (mode == AlphaMode::Mask && opacity < info.material->GetMaskThreshold()))
				continue;

			SkinnedMeshItem item;
			item.transform = transform;
			item.prevTransform = transform;
			item.transformHistory = transformHistory;
			item.entityId = data->entityId;
			item.meshinfo = info;
			item.palette = (meshIndex < data->palettes.size()) ? data->palettes[meshIndex] : nullptr;
			item.poseHistory = data->poseHistory;

			const bool isTransprant = (mode == AlphaMode::Blend);
			const bool twoSided = item.meshinfo.material->GetTwoSided();

			auto pushToLists = [&](bool firstPerson)
			{
				std::vector<SkinnedMeshItem>* list = nullptr;
				if (isTransprant)
					list = twoSided
						? (firstPerson ? &renderData.transparentTwoSideFPItems : &renderData.transparentTwoSideItems)
						: (firstPerson ? &renderData.transparentOneSideFPItems : &renderData.transparentOneSideItems);
				else
					list = twoSided
						? (firstPerson ? &renderData.opaqueTwoSideFPItems : &renderData.opaqueTwoSideItems)
						: (firstPerson ? &renderData.opaqueOneSideFPItems : &renderData.opaqueOneSideItems);
				list->push_back(item);
			};

			if ((target & RenderOverlayDef::SceneView) != 0)
				pushToLists(false);
			if ((target & RenderOverlayDef::FirstPersonView) != 0)
				pushToLists(true);

		}
	}
}
