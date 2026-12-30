#pragma once

#include "EngineExport.h"
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <memory>
#include <variant>
#include "CommonData/AssetGUIDDef.h"

// =================== 虚拟资产 ===================
// 依赖于物理文件，记录物理文件 + 导入配置
// StaticMesh	--- 静态网格体，由一到多个StaticMesh组合而成，也就是std::vector<StaticMesh>，通过解析obj、fbx等文件获得
// Texture		--- 贴图 + 导入配置，png、jpg......
// AnimatedImage --- 动图（目前从 GIF 导入）+ 导入配置；加载时解码、合成整帧并拼成图集，不落盘
// 
// ================== 纯虚拟资产 ====================
// 没有实际的物理文件依赖，只记录虚拟资产的组合，依赖于虚拟资产
// Material		--- 材质球，由一到多个Texture，加上材质属性组合而成，也就是std::map<TextureType,Texture> + Properties;
// StaticModel	--- 模型，由(StaticMesh + Material)的集合组成，其中StaticMesh可以由一个或多个StaticMesh解压获得，通过解压后的StaticMesh下标和材质球下标一一对应连线，理论上来说StaticMesh数量应该与Material数量相等（包括复用的Material）
// Scene		--- 记录World的状态快照
// Sprite		--- 2D 图元：一张 Texture + 若干命名区域（rect / pivot / 九宫格边距），2D 层与 UI 共用

// 新类型只能加在末尾：工程文件里按整数存类型
enum class AssetType {
	Unknown = 0, Texture, Audio, Material, StaticMesh, StaticModel, Scene, Script,
	UiDocument, UiStyle,   // .ui / .uistyle：UI 文档与样式
	SkinnedMesh, SkinnedModel, Skeleton, AnimationClip,
	Sprite, AnimatedImage,
	ParticleEmitter,			// 粒子发射器资产：纯虚拟资产，和 Material 一样没有物理源文件，只存一份 EmitterParams 的 JSON 描述
	HdrEnvironment,			// HDR 环境：等距柱状 .hdr
	AnimationGraph,			// AnimationGraph
	MaxEnumLabel
};

using AssetPath = std::string;
using AssetName = std::string;

struct AssetMeta
{
	AssetGUID guid;
	AssetPath path;
	AssetName name;
	AssetType type;
};

class HY_ENGINE_API IMetadataProvider {
public:
	virtual ~IMetadataProvider() = default;
	virtual std::shared_ptr<AssetMeta> GetAssetMetaByGuid(const AssetGUID& guid) = 0;
};

