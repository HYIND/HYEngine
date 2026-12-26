#pragma once

#include "EngineExport.h"
#include "ECSCore/System.h"
#include "ECSCore/Entity.h"

class HY_ENGINE_API CameraFollowSystem : public System
{
public:
	virtual void postUpdate(float deltaTime) override;

private:
	void ProcessCameraFollow(Entity& cameraEntity, Entity& targetEntity, float deltaTime);
	void ProcessFreeCmaeraFollow(Entity& cameraEntity, Entity& targetEntity, float deltaTime);
};

HY_DECLARE_ECS_TYPE(CameraFollowSystem, "hy.engine.system.CameraFollow");
