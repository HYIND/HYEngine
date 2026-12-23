#pragma once

#include "EngineExport.h"
#include "ECSCore/System.h"

class HY_ENGINE_API LifetimeSystem :public System
{
public:
	virtual void update(float dt) override;
	virtual void preUpdate(float dt) override;
};

HY_DECLARE_ECS_TYPE(LifetimeSystem, "hy.engine.system.Lifetime");
