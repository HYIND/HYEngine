#include "Helper/AssetHelper.h"

#include "SceneCodec/ModuleHostServices.h"
#include "VulkanRenderEngine/Base/SkinnedModel.h"
#include "VulkanRenderEngine/Base/Skeleton.h"
#include "VulkanRenderEngine/Base/AnimationClip.h"
#include "Render/Animation/AnimationGraph.h"

namespace
{
	const NComponentCodec::ModuleHostServices* g_hostServices = nullptr;

	std::shared_ptr<void> ResolveAssetByRef(const char* assetRef, AssetType assetType)
	{
		if (!g_hostServices || !g_hostServices->resolveAsset || !assetRef || !*assetRef)
			return nullptr;
		return g_hostServices->resolveAsset(g_hostServices->serviceOwner, assetRef, assetType);
	}
}

void AssetHelper::SetHostServices(const NComponentCodec::ModuleHostServices* services)
{
	g_hostServices = services;
}

std::shared_ptr<StaticModel> AssetHelper::ResolveStaticModel(const char* assetRef)
{
	return std::static_pointer_cast<StaticModel>(ResolveAssetByRef(assetRef, AssetType::StaticModel));
}

std::shared_ptr<const EffectDefinition> AssetHelper::ResolveEffect(const char* assetRef)
{
	return std::static_pointer_cast<EffectDefinition>(ResolveAssetByRef(assetRef, AssetType::Effect));
}

std::shared_ptr<SkinnedModel> AssetHelper::ResolveSkinnedModel(const char* assetRef)
{
	return std::static_pointer_cast<SkinnedModel>(ResolveAssetByRef(assetRef, AssetType::SkinnedModel));
}

std::shared_ptr<Skeleton> AssetHelper::ResolveSkeleton(const char* assetRef)
{
	return std::static_pointer_cast<Skeleton>(ResolveAssetByRef(assetRef, AssetType::Skeleton));
}

std::shared_ptr<AnimationClip> AssetHelper::ResolveAnimationClip(const char* assetRef)
{
	return std::static_pointer_cast<AnimationClip>(ResolveAssetByRef(assetRef, AssetType::AnimationClip));
}

std::shared_ptr<AnimationGraph> AssetHelper::ResolveAnimationGraph(const char* assetRef)
{
	return std::static_pointer_cast<AnimationGraph>(ResolveAssetByRef(assetRef, AssetType::AnimationGraph));
}
