#pragma once

#include "EngineExport.h"
// 粒子发射器参数的 JSON 编解码：不重新实现一套序列化逻辑，而是直接借用已经注册好的
// "engine.particle_emitter" 组件编解码器（BuiltInCodecs.cpp 里那一大段 14 类
// Generator/Updater 的 Encode/Decode）。做法是现造一个一次性的 World + Entity，
// 挂上 ParticleEmitter 组件，把参数塞进去/取出来，调用已注册的 codec.encode/decode。
//
// 好处：ParticleEmitterAsset（资产）和 ParticleEmitter 组件（场景里的实例）用的是
// 同一份序列化代码，不会出现两份格式慢慢长歪的问题；且完全不用改动 BuiltInCodecs.cpp，
// 不影响任何已跑通的组件序列化路径。
//
// 仅在编辑器 / 资产读写路径调用（不是每帧热路径），一次性 World 构造的开销可以忽略。

#include "Render/Components/ParticleEmitter.h"
#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/Material.h"
#include <nlohmann/json.hpp>
#include <functional>

namespace NParticleEmitterParamsCodec
{
	using Json = nlohmann::json;
	// 和 SceneCodec::Deserialize 用的是同一套签名：按 GUID 换回真正的运行时资源。
	// 不传（默认值）时跳过解析，渲染器槛位只留 GUID 字符串，没有可画的 material/model 指针——
	// 这和场景里一个 ParticleEmitter 组件刚解码完、resolveReferences 还没跑时的状态是一样的。
	using ResolveModelAssetFn = std::function<std::shared_ptr<StaticModel>(const AssetGUID&)>;
	using ResolveMaterialAssetFn = std::function<std::shared_ptr<Material>(const AssetGUID&)>;

	// 成功返回编码后的 JSON；EmitterParams 本身没有校验失败的情况，总是成功。
	HY_ENGINE_API Json Encode(const EmitterParams& params);

	// 从 JSON 还原 EmitterParams；json 格式不对/未注册 codec 时返回 false，out 保持不变。
	// 传入解析回调时，会顺带把 billboardRenderer/meshRenderer 的 materialGuid/modelGuid 解析成真正的指针
	// （调用 ResolveRendererAssets，见下）；不传就只还原 GUID。
	bool Decode(const Json& json, EmitterParams& out,
		const ResolveModelAssetFn& resolveModelAsset = {},
		const ResolveMaterialAssetFn& resolveMaterialAsset = {});

	// 公共帮助函数：按 params.renderer 里存的 materialGuid/modelGuid 调用解析回调，把结果填进
	// billboardRenderer->material / meshRenderer->model / meshRenderer->material。
	// SceneCodec::Deserialize 里场景级的 ParticleEmitter 解析和这里资产级的解析共用这一份逻辑，
	// 避免两处分别维护同一段 GUID 换指针的代码、慢慢长歪。
	HY_ENGINE_API void ResolveRendererAssets(EmitterParams& params,
		const ResolveModelAssetFn& resolveModelAsset,
		const ResolveMaterialAssetFn& resolveMaterialAsset);
}
