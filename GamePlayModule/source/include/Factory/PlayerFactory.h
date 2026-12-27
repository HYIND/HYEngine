#pragma once

#include "glm/glm.hpp"
#include "glm/gtc/quaternion.hpp"
#include "ECSCore/Entity.h"

class World;

// Spawn parameters for the runtime first-person player.
// Transform origin of the player is the center of the standing capsule.
struct PlayerSpawnParams
{
	glm::vec3 position{ 0.0f, 1.5f, -8.0f };
	glm::quat rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
	glm::vec3 eyeOffset{ 0.0f, 0.8f, 0.0f };
	float cameraPitch = 0.0f;
	float cameraFov = 80.0f;
};

// Creates the runtime first-person player entity (input + controller + movement + health + capsule physics)
// and its follow camera. The editor does not expose gameplay-only tags such as TagPlayer / TagCurrentControl,
// so the demo spawns these entities at runtime instead of placing them in the scene.
class PlayerFactory
{
public:
	static Entity CreatePlayer(World& world, const PlayerSpawnParams& params = PlayerSpawnParams{});
	static Entity CreateFirstPersonCamera(World& world, Entity target, const PlayerSpawnParams& params = PlayerSpawnParams{});
	// 创建挂在相机下的默认步枪：WeaponBasic/WeaponState + 第一人称枪模。
	// 枪模优先用编辑器导入的 DemoRifle 蒙皮模型（Idle/Fire/Reload 骨骼动画），
	// 资产解析不可用时退回深色方块占位。本地 Transform 为相对相机的偏移。
	static Entity CreateDefaultWeapon(World& world, Entity camera);
	static Entity CreatePlayerWithCamera(World& world, const PlayerSpawnParams& params = PlayerSpawnParams{});
};
