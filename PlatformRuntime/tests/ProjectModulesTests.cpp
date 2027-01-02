#include "EngineRuntime.h"
#include <filesystem>
#include <iostream>

// Run from the repository root after building the Release demo.
int main()
{
	namespace fs = std::filesystem;
	auto hasGameplay = [] {
		for (const auto& codec : NComponentCodec::GetComponentCodecs())
			if (codec.moduleId == "hy.gameplay") return true;
		return false;
	};
	const auto demo = fs::absolute("bin/temp/project2");
	const auto project = (demo / "TestFPSDemo.project").string();
	EngineRuntime runtime;
	EngineRuntimeConfig config;
	config.hostType = EngineHostType::Editor;
	config.modules.clear();
	bool trusted = false;
	config.confirmProjectCode = [&](const auto&) { return trusted; };
	std::string error;
	if (!runtime.Initialize(config) || hasGameplay()) return 1;
	if (runtime.OpenProject(project, &error) || runtime.IsProjectOpen() || hasGameplay()) return 2;
	trusted = true;
	if (!runtime.OpenProject(project, &error) || !hasGameplay())
	{
		std::cerr << error << std::endl;
		return 3;
	}
	if (runtime.HasPendingModuleChanges()) return 4;
	auto modules = runtime.GetProjectManager()->GetModules();
	if (modules.size() != 1) return 5;
	auto temp = fs::absolute("output") / ("ModuleTest-" + std::to_string(
		std::chrono::steady_clock::now().time_since_epoch().count()));
	fs::create_directories(temp);
	ProjectManager other;
	if (!other.CreateProject(temp.string(), "Test")) return 6;
	auto file = other.GetProjectFileFullPath();
	if (!runtime.OpenProject(file, &error) || hasGameplay()) return 7;
	auto* manager = runtime.GetProjectManager();
	if (manager->SaveModules({ modules[0], modules[0] }, error)) return 8;
	auto outside = modules;
	outside[0].release = "../bad.dll";
	if (manager->SaveModules(outside, error)) return 9;
	if (!manager->SaveModules(modules, error) || !runtime.HasPendingModuleChanges()) return 10;
	if (hasGameplay()) return 11; // Saving settings must not change loaded modules.
	if (runtime.OpenProject(file, &error) || error.find("hy.gameplay") == std::string::npos) return 12;
	auto target = temp / modules[0].release;
	fs::create_directories(target.parent_path());
	fs::copy_file(demo / modules[0].release, target);
	auto wrong = modules[0];
	wrong.id = "wrong";
	if (!other.SaveModules({ wrong }, error) || runtime.OpenProject(file, &error) || hasGameplay()) return 13;
	if (!other.SaveModules({ modules[0], wrong }, error) || runtime.OpenProject(file, &error) || hasGameplay()) return 14;
	modules[0].enabled = false;
	if (!other.SaveModules(modules, error) || !runtime.OpenProject(file, &error) || hasGameplay()) return 15;
	if (!runtime.OpenProject(project, &error) || !hasGameplay()) return 16;
	runtime.CloseProject();
	if (hasGameplay()) return 17;
	runtime.Shutdown();
	fs::remove(target);
	fs::remove(target.parent_path());
	fs::remove(target.parent_path().parent_path());
	fs::remove(file);
	std::cout << "Project module checks passed\n";
}
