#pragma once

#include "ECSCore/System.h"
#include "ECSCore/Entity.h"

class HealthSystem :public System
{
public:
	virtual void onAttach(World& world) override;
	virtual void update(float deltaMilliseconds) override;

private:
	void processDamageEvent(Entity source, Entity target, int damage);
	void updateRegeneration(float deltaSeconds);
};

HY_DECLARE_ECS_TYPE(HealthSystem, "hy.gameplay.system.Health");
