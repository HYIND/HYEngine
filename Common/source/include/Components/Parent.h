#pragma once

#include "ECSCore/IComponent.h"
#include "ECSCore/Entity.h"

// 场景树父节点：空或失效视为根。
// 修改父子关系请走 World::SetParent / ClearParent（会校验自引用和成环）。
struct Parent : public IComponent
{
	Entity parent;
};

HY_DECLARE_ECS_TYPE(Parent, "engine.parent");
