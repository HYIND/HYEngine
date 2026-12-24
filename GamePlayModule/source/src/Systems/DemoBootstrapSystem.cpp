#include "Systems/DemoBootstrapSystem.h"
#include "Factory/PlayerFactory.h"
#include "Factory/EnemyFactory.h"
#include "Components/PatrolAgent.h"
#include "Components/CharacterState.h"
#include "Components/Movement.h"
#include "Components/Physics.h"

#include "ECSCore/World.h"
#include "GamePlayComponents.h"
#include "UiRouter.h"
#include "UserSettings.h"
#include "UI/UiDom.h"

#include <iostream>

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

		// 主菜单场景不生成玩家与假人；关卡场景才生成。场景里已有玩家时不重复生成。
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
			const Entity player = PlayerFactory::CreatePlayerWithCamera(world, spawnParams);
			const Entity camera = world.GetMainCameraEntity();

			std::cout << "[DemoBootstrap] spawned player entity=" << player.getId()
				<< " camera entity=" << camera.getId() << std::endl;

			// 场景已放置角色时保留场景布置，仅为没有角色的测试场景生成占位目标。
			if (world.getEntitiesWith<TagEnemy>().empty())
			{
				// 假人目标：正前方一个 + 两侧各一个。
				const glm::vec3 dummyPositions[] = {
					glm::vec3(-2.5f, 1.4f, 2.0f),
					glm::vec3(14.0f, 1.4f, 8.0f),
					glm::vec3(24.0f, 1.4f, 25.0f),
				};
				for (const glm::vec3& position : dummyPositions)
				{
					DummySpawnParams params;
					params.position = position;
					params.maxHealth = 100;
					// 左侧假人继续用 PatrolAgent 演示两点巡逻；其余启用 EnemyAI 主动索敌/开火
					params.enableAI = position.x >= 0.0f;
					Entity dummy = EnemyFactory::CreateDummy(world, params);
					// The left placeholder demonstrates a two-point patrol.
					if (position.x < 0.0f)
					{
						dummy.addComponent<Movement>();
						dummy.addComponent<PatrolAgent>();
						dummy.addComponent<CharacterState>();
						auto& physics = dummy.getComponent<Physics>();
						physics.bodyType = Physics::BodyType::Dynamic;
						physics.isCharacter = true;
						physics.walkSpeed = 1.6f;
						physics.stepHeight = 0.3f;
					}
					std::cout << "[DemoBootstrap] spawned dummy entity=" << dummy.getId()
						<< " at (" << position.x << ", " << position.y << ", " << position.z << ")" << std::endl;
				}
			}
		}
		else if (router.InMenu())
		{
			std::cout << "[DemoBootstrap] menu scene" << std::endl;
		}
	}

	// 首帧文档还没加载好时，下一帧继续补上界面显隐；平时这里是空转。
	router.Update(world);
}
