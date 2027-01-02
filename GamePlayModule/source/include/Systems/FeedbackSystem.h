#pragma once

#include "ECSCore/System.h"
#include "ECSCore/Entity.h"

#include <glm/glm.hpp>

#include <memory>
#include <vector>

class StaticModel;
struct WeaponShootEvent;

// 射击反馈：监听 WeaponShootEvent，生成枪口粒子闪光、弹道拖尾和命中粒子火花。
// 枪口与命中都用引擎 EffectComponent（加色柔边 billboard，纯自发光）：不产生瞬时点光源，
// 低头看地面不会被点光照亮；敌人和场景命中共用同一套粒子爆发效果。
class FeedbackSystem : public System
{
public:
	virtual void onAttach(World& world) override;
	virtual void postUpdate(float deltaTime) override;

private:
	struct TimedEntity
	{
		Entity entity;
		float lifetime = 0.0f;
		float remaining = 0.0f;
	};

	void onWeaponShoot(const WeaponShootEvent& event);
	void updateFootsteps(float deltaTime);
	void ensureModels();
	// 枪口粒子：核心暖白柔边闪光 + 沿枪管方向喷出的火星/火药焰。
	// position/dir 已换算到第一人称叠加层的显示空间；sizeScale/distanceScale 是枪模空间到
	// 叠加后显示空间的横向/纵向缩放（见 FeedbackSystem.cpp 的 ResolveDisplayMuzzle）。
	void spawnMuzzleFlash(const glm::vec3& position, const glm::vec3& dir, float sizeScale, float distanceScale, Entity weapon);
	// 每帧（postUpdate，相机/武器位姿已更新）把枪口发射器和已喷出的粒子一起搬到当前显示空间枪口，
	// 避免走动/转视角时粒子留在旧位置与枪口错开；搬完重建粒子帧快照供本帧渲染
	void updateMuzzleFollowers();
	// 每帧（postUpdate）把还活着的弹道拖尾起点重新贴到当前显示空间枪口，避免走动/转视角时白线起点偏移
	void updateTracers();
	// 命中粒子：中心高亮闪光 + 沿命中法线半球飞散的火花碎片
	void spawnHitBurst(const glm::vec3& point, const glm::vec3& normal);
	void spawnTimedEntity(Entity entity, float lifetime);

	// 枪口粒子跟随项：发射器实体每帧贴到显示空间枪口位置，已发射粒子按位置差整体搬移
	struct MuzzleFollower
	{
		Entity emitter;
		Entity weapon;
		float forwardOffsetScale = 1.0f;     // 相对 0.12m 枪口前移量的倍数（闪光 1.0 / 火星 1.3）
		glm::vec3 lastPosition{ 0.0f };      // 上帧发射器所在的显示空间位置（算粒子搬移 delta）
	};

	// 弹道拖尾跟随项：起点每帧贴到显示空间枪口，终点固定（命中点/最大射程）
	struct TracerFollower
	{
		Entity tracer;
		Entity weapon;
		glm::vec3 endPoint{ 0.0f };
	};

	std::vector<TimedEntity> m_effects;
	std::vector<MuzzleFollower> m_muzzleFollowers;
	std::vector<TracerFollower> m_tracers;
	std::shared_ptr<StaticModel> m_tracerModel;
	EntityID m_footstepPlayerId = Entity::INVALID_ID;
	glm::vec3 m_lastFootstepPosition{ 0.0f };
	float m_footstepDistance = 0.0f;		// 累计水平位移，达到一个步幅触发一次脚步
	float m_footstepIdleSeconds = 0.0f;		// 连续没有水平位移的时长（容忍物理 60Hz / 逻辑 165Hz 的零位移帧）
	bool m_hasFootstepPosition = false;
};

HY_DECLARE_ECS_TYPE(FeedbackSystem, "hy.gameplay.system.Feedback");
