#pragma once

#include "EngineExport.h"
#include "ECSCore/IComponent.h"
#include "CommonData/AssetGUIDDef.h"
#include <memory>

class Texture2D;

struct HY_ENGINE_API AreaLightTextureRuntime : public IComponent
{
	std::shared_ptr<Texture2D> texture;
	AssetGUID sourceGUID;

	AreaLightTextureRuntime() = default;
	AreaLightTextureRuntime(const std::shared_ptr<Texture2D>& tex, const AssetGUID& guid)
		: texture(tex), sourceGUID(guid) {
	}
	virtual void OnRemove(const Entity& e) {
		texture.reset();
		sourceGUID.clear();
	}
};

HY_DECLARE_ECS_TYPE(AreaLightTextureRuntime, "engine.area_light_texture_runtime");
