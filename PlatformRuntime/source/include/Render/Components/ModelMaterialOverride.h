#pragma once

#include "EngineExport.h"
#include "VulkanRenderEngine/Base/Material.h"

// Model 组件逐槽材质覆盖：一个槽只可能是两种来源之一，互斥由数据结构保证。
// - Asset：指向材质资产（GUID）
// - Properties：无资产材质，属性存在场景里；默认 MaterialProperties{} 即默认白色材质
struct ModelMaterialOverride
{
	enum class Kind : uint8_t
	{
		Asset,
		Properties
	};

	Kind kind = Kind::Properties;
	AssetGUID guid;
	MaterialProperties properties;

	static ModelMaterialOverride FromAsset(const AssetGUID& assetGuid)
	{
		return ModelMaterialOverride{ Kind::Asset, assetGuid, {} };
	}
	static ModelMaterialOverride FromProperties(const MaterialProperties& props)
	{
		return ModelMaterialOverride{ Kind::Properties, {}, props };
	}
};
