#pragma once

#include "ECSCore/System.h"

// Creates the runtime first-person player + camera once per scene when the scene is running
// (Game host, or the editor's Play mode). The editor's editing state never updates systems,
// so this does not run while editing.
class DemoBootstrapSystem : public System
{
public:
	void update(float deltaTime) override;
	bool HasBootstrapped() const { return m_bootstrapped; }

private:
	bool m_bootstrapped = false;
};

HY_DECLARE_ECS_TYPE(DemoBootstrapSystem, "hy.gameplay.system.DemoBootstrap");
