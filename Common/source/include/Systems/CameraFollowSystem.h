#pragma once

#include "ECSCore/System.h"
#include "ECSCore/Entity.h"

class CameraFollowSystem : public System
{
public:
	virtual void postUpdate(float deltaTime) override;

private:
	void ProcessCameraFollow(Entity& cameraEntity, Entity& targetEntity);
	void ProcessFreeCmaeraFollow(Entity& cameraEntity, Entity& targetEntity);
};

HY_DECLARE_ECS_TYPE(CameraFollowSystem, "hy.engine.system.CameraFollow");
