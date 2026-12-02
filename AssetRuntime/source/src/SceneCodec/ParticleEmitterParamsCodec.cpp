#include "SceneCodec/ParticleEmitterParamsCodec.h"
#include "SceneCodec/ComponentCodec.h"
#include "ECSCore/World.h"

namespace
{
	// 找一次就够：组件 codec 列表是静态的（首次调用 GetComponentCodecs() 时生成一次）
	const NComponentCodec::ComponentCodec* FindParticleEmitterCodec()
	{
		for (const auto& codec : NComponentCodec::GetComponentCodecs())
			if (codec.type == "engine.particle_emitter")
				return &codec;
		return nullptr;
	}
}

nlohmann::json NParticleEmitterParamsCodec::Encode(const EmitterParams& params)
{
	const auto* codec = FindParticleEmitterCodec();
	if (!codec || !codec->encode)
		return Json::object();

	World scratch;
	Entity entity = scratch.createEntity();
	auto& emitter = entity.addComponent<ParticleEmitter>();
	emitter.emitterParams = params;
	return codec->encode(entity);
}

bool NParticleEmitterParamsCodec::Decode(const Json& json, EmitterParams& out,
	const ResolveModelAssetFn& resolveModelAsset, const ResolveMaterialAssetFn& resolveMaterialAsset)
{
	const auto* codec = FindParticleEmitterCodec();
	if (!codec || !codec->decode)
		return false;

	World scratch;
	Entity entity = scratch.createEntity();
	entity.addComponent<ParticleEmitter>();
	if (!codec->decode(entity, json))
		return false;

	out = entity.getComponent<ParticleEmitter>().emitterParams;
	ResolveRendererAssets(out, resolveModelAsset, resolveMaterialAsset);
	return true;
}

void NParticleEmitterParamsCodec::ResolveRendererAssets(EmitterParams& params,
	const ResolveModelAssetFn& resolveModelAsset, const ResolveMaterialAssetFn& resolveMaterialAsset)
{
	// 和 SceneCodec::Deserialize 里场景级 ParticleEmitter 解析的那段完全一致的逻辑
	// （两处共用这份函数，不是各写一份）：Billboard 只解材质；Mesh 的 Custom 类型解模型，
	// 任意类型都可选解材质（Cube/Sphere 内置几何 + 可选材质球）。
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
