#pragma once

#include "EngineExport.h"
#include "ECSCore/TypeKey.h"

class Entity;

class HY_ENGINE_API IComponent
{
public:
	IComponent() = default;
	virtual ~IComponent() = default;
	// 组件添加时
	virtual void OnAdd(const Entity& e) {}
	// 组件移除时
	virtual void OnRemove(const Entity& e) {}

	virtual bool ShouldDuplicate() const
	{
		return true;
	}
};
