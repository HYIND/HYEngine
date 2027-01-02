#pragma once

#include <memory>

namespace NComponentCodec
{
	struct ModuleHostServices;
}

// 前置声明的 class/struct 必须与引擎里的真实定义一致（Skeleton 是 struct，其余两个是 class），
// 否则 MSVC 的模板参数修饰名会不同（VSkeleton / USkeleton），链接时报 LNK2001。
class StaticModel;
struct EffectDefinition;
class SkinnedModel;
struct Skeleton;
class AnimationClip;
struct AnimationGraph;

// 模块侧资产解析入口：GamePlayModule 自己不能直接访问 ProjectManager，
// 由 EngineRuntime 通过 ModuleHostServices 的 resolve* 回调把工程里已导入的资产传进来。
// assetRef 可以是资产 GUID，也可以是工程内资源路径（与 .project 里 assetmetas 的 "path" 一致）；
// 宿主先按 GUID 解析，失败再按路径解析。模块里优先传路径，重新导入换 GUID 时不用改代码。
// 宿主没接解析服务（比如老宿主 / 单元测试）时全部返回空，调用方自行降级。
namespace AssetHelper
{
	void SetHostServices(const NComponentCodec::ModuleHostServices* services);

	std::shared_ptr<StaticModel> ResolveStaticModel(const char* assetRef);
	std::shared_ptr<const EffectDefinition> ResolveEffect(const char* assetRef);
	std::shared_ptr<SkinnedModel> ResolveSkinnedModel(const char* assetRef);
	std::shared_ptr<Skeleton> ResolveSkeleton(const char* assetRef);
	std::shared_ptr<AnimationClip> ResolveAnimationClip(const char* assetRef);
	std::shared_ptr<AnimationGraph> ResolveAnimationGraph(const char* assetRef);
}
