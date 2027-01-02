#include "SceneCodec/SceneCodec.h"
#include "Components/Script.h"
#include "Components/Parent.h"
#include "Components/Transform.h"
#include "Render/Components/RenderStaticModel.h"
#include "Render/Components/RenderSkinnedModel.h"
#include "Render/Components/AnimationController.h"
#include "Render/Components/ParticleEmitter.h"
#include "SceneCodec/EffectCodec.h"
#include "Components/RenderLight.h"
#include "Render/Components/AreaLightTextureRuntime.h"
#include "Render/Components/SkyBox.h"
#include "VulkanRenderEngine/Base/Skeleton.h"
#include "VulkanRenderEngine/Base/AnimationClip.h"
#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/SkinnedModel.h"

using namespace NComponentCodec;

using Json = nlohmann::json;

bool SceneCodec::LoadFromJson(const Json& content)
{
	if (!content.is_object())
		return false;

	std::string name;
	Json settings;
	std::vector<EntityData> loadedEntities;

	try
	{
		const auto formatVersion = content.value("formatVersion", CurrentFormatVersion);
		if (formatVersion > CurrentFormatVersion)
			return false;

		settings = content.value("settings", Json::object());
		Json entities = content.value("entities", Json::array());
		if (!settings.is_object() || !entities.is_array())
			return false;

		name = content.value("name", std::string{});
		loadedEntities.reserve(entities.size());

		for (const auto& entityJson : entities)
		{
			if (!entityJson.is_object())
				return false;

			EntityData entity;
			entity.id = entityJson.value("id", std::string{});
			entity.name = entityJson.value("name", std::string{});
			entity.parentId = entityJson.value("parentId", std::string{});

			Json components = entityJson.value("components", Json::array());
			if (!components.is_array())
				return false;

			entity.components.reserve(components.size());
			for (const auto& componentJson : components)
			{
				if (!componentJson.is_object())
					return false;

				ComponentData component;
				component.type = componentJson.value("type", std::string{});
				if (component.type.empty())
					return false;
				component.data = componentJson.value("data", Json::object());
				entity.components.push_back(std::move(component));
			}

			loadedEntities.push_back(std::move(entity));
		}
	}
	catch (const std::exception&)
	{
		return false;
	}

	_name = std::move(name);
	_settings = std::move(settings);
	_entities = std::move(loadedEntities);
	return true;
}

Json SceneCodec::SaveToJson() const
{
	Json content;
	content["formatVersion"] = CurrentFormatVersion;
	content["name"] = _name;
	content["settings"] = _settings;
	content["entities"] = Json::array();

	for (const auto& entity : _entities)
	{
		Json entityJson;
		entityJson["id"] = entity.id;
		entityJson["name"] = entity.name;
		entityJson["parentId"] = entity.parentId;
		entityJson["components"] = Json::array();
		for (const auto& component : entity.components)
		{
			entityJson["components"].push_back({
				{"type", component.type},
				{"data", component.data}
				});
		}
		content["entities"].push_back(std::move(entityJson));
	}

	return content;
}

bool SceneCodec::Serialize(World& world, const std::function<bool(Entity)>& includeEntity)
{
	std::vector<EntityData> entities;
	const auto& codecs = GetComponentCodecs();

	try
	{
		for (Entity entity : world.getAllEntity())
		{
			if (includeEntity && !includeEntity(entity))
				continue;

			EntityData entityData;
			entityData.id = std::to_string(entity.getId());
			if (auto* parent = entity.tryGetComponent<Parent>(); parent && parent->parent)
				entityData.parentId = std::to_string(parent->parent.getId());
			for (const auto& codec : codecs)
			{
				if (!codec.has(entity))
					continue;

				entityData.components.push_back({ codec.type, codec.encode(entity) });
				if (entityData.name.empty() && codec.getName)
					entityData.name = codec.getName(entity);
			}
			entities.push_back(std::move(entityData));
		}
	}
	catch (const std::exception&)
	{
		return false;
	}

	_entities = std::move(entities);
	return true;
}

bool SceneCodec::Deserialize(
	World& world,
	const std::function<std::shared_ptr<ScriptSourceData>(const AssetGUID&)>& resolveScriptAsset,
	const std::function<std::shared_ptr<StaticModel>(const AssetGUID&)>& resolveModelAsset,
	const std::function<std::shared_ptr<SkinnedModel>(const AssetGUID&)>& resolveSkinnedModelAsset,
	const std::function<std::shared_ptr<Skeleton>(const AssetGUID&)>& resolveSkeletonAsset,
	const std::function<std::shared_ptr<AnimationClip>(const AssetGUID&)>& resolveAnimationClipAsset,
	const std::function<std::shared_ptr<Material>(const AssetGUID&)>& resolveMaterialAsset,
	const std::function<std::shared_ptr<Texture2D>(const AssetGUID&)>& resolveAreaLightTextureAsset,
	const std::function<std::shared_ptr<TextureCube>(const AssetGUID&)>& resolveEnvironmentCubeAsset,
	const std::function<std::shared_ptr<AnimationGraph>(const AssetGUID&)>& resolveAnimationGraphAsset,
	const std::function<std::shared_ptr<const EffectDefinition>(const AssetGUID&)>& resolveEffectAsset) const
{
	const auto& codecs = GetComponentCodecs();
	std::vector<Entity> entityHandles;
	std::unordered_map<std::string, Entity> entitiesById;

	try
	{
		for (const auto& entityData : _entities)
		{
			Entity entity = world.createEntity();
			entityHandles.push_back(entity);
			if (!entityData.id.empty())
				entitiesById.emplace(entityData.id, entity);
		}

		for (size_t entityIndex = 0; entityIndex < _entities.size(); ++entityIndex)
		{
			const auto& entityData = _entities[entityIndex];
			Entity entity = entityHandles[entityIndex];

			for (const auto& componentData : entityData.components)
			{
				auto codec = std::find_if(codecs.begin(), codecs.end(), [&](const ComponentCodec& item) {
					return item.type == componentData.type;
					});
				if (codec == codecs.end())
					continue;
				if (!codec->decode(entity, componentData.data))
					continue;
			}

			for (const auto& componentData : entityData.components)
			{
				auto codec = std::find_if(codecs.begin(), codecs.end(), [&](const ComponentCodec& item) {
					return item.type == componentData.type;
					});
				if (codec != codecs.end() && codec->resolveReferences && codec->has(entity))
					codec->resolveReferences(entity, componentData.data, entitiesById);
			}

			if (!entityData.name.empty())
			{
				for (const auto& codec : codecs)
				{
					if (codec.setName && codec.has(entity))
					{
						codec.setName(entity, entityData.name);
						break;
					}
				}
			}

		}

		// Restore scene tree links after every entity and component exists.
		for (size_t entityIndex = 0; entityIndex < _entities.size(); ++entityIndex)
		{
			const auto& entityData = _entities[entityIndex];
			if (entityData.parentId.empty())
				continue;
			const Entity child = entityHandles[entityIndex];
			const auto parentIt = entitiesById.find(entityData.parentId);
			if (parentIt == entitiesById.end() || parentIt->second == child)
				continue;
			const Entity parent = parentIt->second;
			if (child.hasComponent<Transform>() && parent.hasComponent<Transform>())
				child.addComponent<Parent>().parent = parent;
		}

		for (Entity entity : entityHandles)
		{
			auto script = entity.tryGetComponent<Script>();
			if (!script || !script->data || script->data->scriptGuid.empty())
				continue;

			if (!resolveScriptAsset)
				continue;

			auto sourceData = resolveScriptAsset(script->data->scriptGuid);
			if (!sourceData || sourceData->scriptGuid != script->data->scriptGuid)
				continue;

			script->data = std::move(sourceData);
			script->needReload = true;
		}

		for (Entity entity : entityHandles)
		{
			auto renderModel = entity.tryGetComponent<RenderStaticModel>();
			if (!renderModel || !renderModel->model)
				continue;

			const auto& guid = renderModel->model->GetAssetGUID();
			if (guid.empty() || !resolveModelAsset)
				continue;
			auto model = resolveModelAsset(guid);
			if (!model || model->GetAssetGUID() != guid)
				continue;

			const bool hasOverrides = !renderModel->materialOverrides.empty();
			auto instanceModel = hasOverrides ? model->Clone(false, false) : std::move(model);
			auto& meshInfos = instanceModel->GetMeshInfos();
			for (const auto& [index, override] : renderModel->materialOverrides)
			{
				if (index >= meshInfos.size())
					continue;
				auto& currentMaterial = meshInfos[index].material;
				switch (override.kind)
				{
				case ModelMaterialOverride::Kind::Asset:
					if (currentMaterial && currentMaterial->GetAssetGUID() == override.guid)
						break;
					if (resolveMaterialAsset)
					{
						auto overrideMaterial = resolveMaterialAsset(override.guid);
						if (overrideMaterial && overrideMaterial->GetAssetGUID() == override.guid)
							currentMaterial = std::move(overrideMaterial);
					}
					break;
				case ModelMaterialOverride::Kind::Properties:
					currentMaterial = std::make_shared<Material>(override.properties);
					break;
				}
			}
			renderModel->model = std::move(instanceModel);
		}

		for (Entity entity : entityHandles)
		{
			auto renderModel = entity.tryGetComponent<RenderSkinnedModel>();
			if (!renderModel || !renderModel->model)
				continue;

			const auto& guid = renderModel->model->GetAssetGUID();
			if (guid.empty() || !resolveSkinnedModelAsset)
				continue;
			auto model = resolveSkinnedModelAsset(guid);
			if (!model || model->GetAssetGUID() != guid)
				continue;

			const bool hasOverrides = !renderModel->materialOverrides.empty();
			auto instanceModel = hasOverrides ? model->Clone(false, false) : std::move(model);
			auto& meshInfos = instanceModel->GetMeshInfos();
			for (const auto& [index, override] : renderModel->materialOverrides)
			{
				if (index >= meshInfos.size())
					continue;
				auto& currentMaterial = meshInfos[index].material;
				switch (override.kind)
				{
				case ModelMaterialOverride::Kind::Asset:
					if (currentMaterial && currentMaterial->GetAssetGUID() == override.guid)
						break;
					if (resolveMaterialAsset)
					{
						auto overrideMaterial = resolveMaterialAsset(override.guid);
						if (overrideMaterial && overrideMaterial->GetAssetGUID() == override.guid)
							currentMaterial = std::move(overrideMaterial);
					}
					break;
				case ModelMaterialOverride::Kind::Properties:
					currentMaterial = std::make_shared<Material>(override.properties);
					break;
				}
			}
			renderModel->model = std::move(instanceModel);
		}

		// 动画控制器：按 GUID 解析骨架、AnimationGraph 资产，并预加载图里引用的所有 AnimationClip。
		for (Entity entity : entityHandles)
		{
			auto ctrl = entity.tryGetComponent<AnimationController>();
			if (!ctrl)
				continue;

			if (!ctrl->skeletonGuid.empty() && resolveSkeletonAsset)
			{
				auto skeleton = resolveSkeletonAsset(ctrl->skeletonGuid);
				if (skeleton && !skeleton->nodes.empty())
					ctrl->skeleton = std::move(skeleton);
			}

			if (!ctrl->graphGuid.empty() && resolveAnimationGraphAsset)
			{
				auto graph = resolveAnimationGraphAsset(ctrl->graphGuid);
				if (graph)
					ctrl->SetGraph(graph, ctrl->graphGuid);
			}

			if (ctrl->graph && resolveAnimationClipAsset)
			{
				for (const auto& state : ctrl->graph->states)
				{
					if (state.clipGuid.empty() || ctrl->clips.contains(state.clipGuid))
						continue;
					if (auto clip = resolveAnimationClipAsset(state.clipGuid))
						ctrl->clips[state.clipGuid] = std::move(clip);
				}
			}
		}

		// 粒子发射器：材质和模型也是独立资产，按 GUID 解析后替换掉解码期只存了 GUID 的槽位。
		for (Entity entity : entityHandles)
		{
			auto* emitter = entity.tryGetComponent<EffectComponent>();
			if (!emitter)
				continue;

			// 和粒子发射器资产的解析共用同一份逻辑（NEffectCodec::ResolveRendererAssets），
			// 不在两处分别维护同一段 GUID 换指针的代码。
			if (resolveEffectAsset && !emitter->effectAsset.empty())
			{
				if (auto definition = resolveEffectAsset(emitter->effectAsset))
				{
					emitter->effect = *definition;
					continue;
				}
			}
			NEffectCodec::ResolveRendererAssets(emitter->effect, resolveModelAsset, resolveMaterialAsset);
		}

		// 面光源纹理:只在打开场景这一刻一次性加载原图、生成 512 拷贝、生成 mip(resolveAreaLightTextureAsset 的实现里做)。
		// 结果不存回 AreaLightData(Common 层不认识 Texture2D),存进同一个 entity 上新挂的 AreaLightTextureRuntime 运行时组件。
		for (Entity entity : entityHandles)
		{
			auto* light = entity.tryGetComponent<RenderLight>();
			if (!light || light->type != LightType::Area)
				continue;

			auto* data = light->GetData<AreaLightData>();
			if (!data || data->textureGUID.empty() || !resolveAreaLightTextureAsset)
				continue;

			auto texture = resolveAreaLightTextureAsset(data->textureGUID);
			if (!texture)
				continue;

			entity.addComponent<AreaLightTextureRuntime>(texture, data->textureGUID);
		}

		// 天空盒：环境资产只在场景里记 GUID，这里统一解析成背景 cube 缓存到组件里；
		// 没有引用 / 资产加载失败 / 不是 HDR 环境时 cube 为空（渲染端视为没有天空盒）。
		for (Entity entity : entityHandles)
		{
			auto* skybox = entity.tryGetComponent<SkyBox>();
			if (!skybox)
				continue;

			skybox->cube.reset();
			if (skybox->environmentGuid.empty() || !resolveEnvironmentCubeAsset)
				continue;

			auto cube = resolveEnvironmentCubeAsset(skybox->environmentGuid);
			if (cube)
				skybox->cube = std::move(cube);
		}
	}
	catch (const std::exception&)
	{
		return false;
	}

	return true;
}
