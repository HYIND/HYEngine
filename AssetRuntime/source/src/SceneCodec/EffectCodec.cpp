#include "SceneCodec/EffectCodec.h"

void NEffectCodec::ResolveRendererAssets(EffectDefinition& definition,
	const ResolveModelAssetFn& resolveModelAsset, const ResolveMaterialAssetFn& resolveMaterialAsset)
{
	for (auto& emitter : definition.emitters)
	for (auto& params : emitter.renderers)
	{
		auto& renderer = params.renderer;
		if (auto* billboardRenderer = std::get_if<ParticleBillboardRenderer>(&renderer))
		{
			if (!billboardRenderer->materialGuid.empty() && resolveMaterialAsset)
			{
				auto material = resolveMaterialAsset(billboardRenderer->materialGuid);
				if (material && material->GetAssetGUID() == billboardRenderer->materialGuid)
					billboardRenderer->material = std::move(material);
				else
					billboardRenderer->material.reset();
			}
		}
		else if (auto* meshRenderer = std::get_if<ParticleMeshRenderer>(&renderer))
		{
			if (!meshRenderer->modelGuid.empty() && resolveModelAsset)
			{
				auto model = resolveModelAsset(meshRenderer->modelGuid);
				if (model && model->GetAssetGUID() == meshRenderer->modelGuid)
					meshRenderer->model = std::move(model);
				else
					meshRenderer->model.reset();
			}

			if (!meshRenderer->materialGuid.empty() && resolveMaterialAsset)
			{
				auto material = resolveMaterialAsset(meshRenderer->materialGuid);
				if (material && material->GetAssetGUID() == meshRenderer->materialGuid)
					meshRenderer->material = std::move(material);
				else
					meshRenderer->material.reset();
			}
		}
	}
}
