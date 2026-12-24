#pragma once

#include "EngineExport.h"
#include "ECSCore/IComponent.h"
#include "CommonData/AssetGUIDDef.h"
#include "VulkanRenderEngine/Base/TextureCube.h"

struct HY_ENGINE_API SkyBox :public Renderable
{
	AssetGUID environmentGuid;					// 序列化保存的 HDR 环境资产引用；为空表示没有天空盒
	std::shared_ptr<TextureCube> cube;			// 运行时缓存，按 environmentGuid 解析资产得到

	SkyBox() {}
	explicit SkyBox(std::shared_ptr<TextureCube> cube) : cube(std::move(cube)) {}
	virtual void OnRemove(const Entity& e) {
		environmentGuid.clear();
		cube.reset();
	}
};

HY_DECLARE_ECS_TYPE(SkyBox, "hy.engine.component.SkyBox");
