#include "Systems/DemoBootstrapSystem.h"
#include "Factory/PlayerFactory.h"

#include "ECSCore/World.h"
#include "GamePlayComponents.h"
#include "UiRouter.h"
#include "UserSettings.h"
#include "UI/UiDom.h"

#include <iostream>
#include <cmath>
#include <glm/gtc/constants.hpp>

namespace
{
	// 与 TestFPSDemo.project 中登记的 hud.ui 资产一致。
	const char* const kHudDocumentGuid = "5f1a2b3c4d5e6f70-9a8b7c6d-5e4f-a3b2-c1d0-e9f876543210";
}

void DemoBootstrapSystem::update(float deltaTime)
{
	(void)deltaTime;

	World& world = getWorld();
	UiRouter& router = GetUiRouter();

	if (!m_bootstrapped)
	{
		// Systems are updated only after the scene has been deserialized and the scene thread started.
		m_bootstrapped = true;

		// 菜单场景/关卡场景的区分与界面显隐、时间缩放、光标状态都由路由统一处理。
		router.OnWorldStarted(world);

		// 主菜单场景不生成玩家；关卡场景只在没有场景玩家时生成玩家。
		if (!router.InMenu())
		{
			// HUD 视图运行时创建（viewName = Hud），不进场景文件；主菜单场景不需要。
			if (!UI::FindDoc(world, "Hud").Valid())
			{
				UI::CreateView(world, kHudDocumentGuid, "Hud", 0);
				std::cout << "[DemoBootstrap] created HUD view" << std::endl;
			}
		}

		if (!router.InMenu() && world.getEntitiesWith<TagPlayer, Transform>().empty())
		{
			PlayerSpawnParams spawnParams;
			spawnParams.cameraFov = static_cast<float>(GetUserSettings().CameraFov());
			// A scene entity marked PlayerSpawnPoint is the authoritative spawn pose.
			// Keep the legacy default if no marked Transform exists.
			for (Entity marker : world.getEntitiesWith<PlayerSpawnPoint, Transform>())
			{
				glm::vec3 position, scale;
				glm::quat rotation;
				if (!world.GetWorldTransformNow(marker, position, rotation, scale))
					continue;
				const glm::vec3 forward = rotation * glm::vec3(0.0f, 0.0f, 1.0f);
				const float horizontalLength = glm::length(glm::vec2(forward.x, forward.z));
				if (horizontalLength < 1e-3f)
					continue;
				const float yaw = std::atan2(forward.z, forward.x);
				spawnParams.rotation = glm::angleAxis(glm::half_pi<float>() - yaw, glm::vec3(0.0f, 1.0f, 0.0f));
				spawnParams.cameraPitch = std::atan2(forward.y, horizontalLength) * 180.0f / glm::pi<float>();
				// The marker is the camera pose. Offset the capsule origin so its follow camera lands exactly there.
				spawnParams.position = position - spawnParams.rotation * spawnParams.eyeOffset;
				break;
			}
			const Entity player = PlayerFactory::CreatePlayerWithCamera(world, spawnParams);
			const Entity camera = world.GetMainCameraEntity();

			std::cout << "[DemoBootstrap] spawned player entity=" << player.getId()
				<< " camera entity=" << camera.getId() << std::endl;
		}
		else if (router.InMenu())
		{
			std::cout << "[DemoBootstrap] menu scene" << std::endl;
		}
	}

	// 首帧文档还没加载好时，下一帧继续补上界面显隐；平时这里是空转。
	router.Update(world);
}
