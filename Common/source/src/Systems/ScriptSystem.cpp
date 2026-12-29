#include "Systems/ScriptSystem.h"

#include "Components/Script.h"
#include "CommonComponent.h"
#include "ECSCore/World.h"


ScriptSystem::ScriptSystem() : System("ScriptSystem")
{}

ScriptSystem::~ScriptSystem()
{}

void ScriptSystem::onAttach(World& world)
{
	_impl = std::make_unique<ScriptSystemVM>(&world);
	_impl->Initialize();
}

void ScriptSystem::onDetach()
{
	if (!_impl)
		return;
	// 必须先把各 ScriptRuntime 的 env 在 Lua 仍存活时释放掉：
	// World 析构顺序是 SystemManager 先于 ComponentManager，_impl.reset() 会关闭 _lua，
	// 之后 ScriptRuntime 组件里的 sol::environment / protected_function 析构会访问已关闭的 lua_State
	_impl->StopAllScripts();
	_impl.reset();
}

void ScriptSystem::update(float deltaTime)
{
	if (!_impl)
		return;

	_impl->CheckRegisterChange();
	_impl->CheckScriptsChange();
	_impl->UpdateScripts(deltaTime / 1000.0f);
}

void ScriptSystem::fixedUpdate(float fixedDeltaTime)
{
	if (!_impl)
		return;

	_impl->FixedUpdateScripts(fixedDeltaTime / 1000.0f);
}

bool ScriptSystem::RegisterScriptModule(const std::string& name, std::unique_ptr<IScriptModule> module)
{
	if (!module || !_impl)
		return false;

	_impl->RegisterModule(name, std::move(module));
	return true;
}
