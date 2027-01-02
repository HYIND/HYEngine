#pragma once

#include "EngineExport.h"

#include "Render/Components/ParticleEmitter.h"
#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/Material.h"
#include <nlohmann/json.hpp>
#include <functional>

namespace NEffectCodec
{
	using Json = nlohmann::json;
	using ResolveModelAssetFn = std::function<std::shared_ptr<StaticModel>(const AssetGUID&)>;
	using ResolveMaterialAssetFn = std::function<std::shared_ptr<Material>(const AssetGUID&)>;

	HY_ENGINE_API Json Encode(const EffectDefinition& params);

	HY_ENGINE_API bool Decode(const Json& json, EffectDefinition& out);
	HY_ENGINE_API void ResolveRendererAssets(EffectDefinition& params,
		const ResolveModelAssetFn& resolveModelAsset,
		const ResolveMaterialAssetFn& resolveMaterialAsset);
}
