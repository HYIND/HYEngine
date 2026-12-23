#pragma once

#include "EngineExport.h"
#include "ECSCore/System.h"
#include "CommonSystems.h"
#include "Input/EngineInputContext.h"

class HY_ENGINE_API InputScriptModule : public IScriptModule
{
public:
	explicit InputScriptModule(World* world);
	virtual void Register(sol::state_view lua, sol::usertype<Entity>& entityType) override;
	virtual std::unordered_map<std::string, ComponentRequestFunc> ComponentRegister() override;

private:
	void RegisterInput(sol::state_view lua, sol::usertype<Entity>& entityType);

private:
	World* _world = nullptr;
};

class HY_ENGINE_API LocalInputSystem :public System
{
public:
	LocalInputSystem() = default;
	explicit LocalInputSystem(std::shared_ptr<EngineInputContext> inputContext);
	virtual void onAttach(World& world) override;
	virtual void preUpdate(float deltaTime) override;

private:
	std::shared_ptr<EngineInputContext> m_inputContext;
};

HY_DECLARE_ECS_TYPE(LocalInputSystem, "hy.engine.system.LocalInput");
