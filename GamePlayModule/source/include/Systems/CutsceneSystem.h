#pragma once

#include "ECSCore/System.h"
#include "ECSCore/Entity.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

class DemoFlowSystem;

// 过场镜头：
// - BossIntro：临时相机从广场侧前方推近 Boss，阶段离开 BossIntro 后恢复原相机；
// - Evacuation：临时相机从直升机侧后推近到机侧 → 随直升机垂直离地 → 跟着它环绕场景中心升高
//   （机位在环绕圆外侧略靠后，视线在直升机与场景中心之间，随环绕把整个街区扫一遍）→
//   最后一段脱离跟拍，停在原地目送直升机加速飞远（默认 4 秒）。阶段离开 Evacuation（进入 Victory
//   结算）时恢复原相机。
// 过场期间通过 UiRouter 的过场模式冻结玩法输入并隐藏 HUD，AI/移动/武器通过 InCutscene() 停止更新。
class CutsceneSystem : public System
{
public:
	void update(float deltaMilliseconds) override;

private:
	enum class Kind { None, Opening, BossIntro, Lockdown, Evacuation };

	void BeginOpening(World& world, DemoFlowSystem& flow);
	void BeginBossIntro(World& world, float durationSeconds);
	void UpdateLockdown(World& world, DemoFlowSystem& flow);
	void BeginEvacuation(World& world);
	void UpdateEvacuation(World& world, float deltaSeconds);
	void End(World& world);

	bool m_active = false;
	Kind m_kind = Kind::None;
	float m_elapsed = 0.0f;
	float m_duration = 2.0f;
	Entity m_camera;
	Entity m_previousCamera;

	// BossIntro
	glm::vec3 m_startPosition{ 0.0f };
	glm::vec3 m_endPosition{ 0.0f };
	glm::vec3 m_lookAt{ 0.0f };
	glm::quat m_openingStartRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
	glm::quat m_openingEndRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
	glm::vec3 m_openingEndScale{ 1.0f };
	float m_openingEndFov = 80.0f;
	bool m_openingHadCameraFollow = false;
	bool m_openingFollowWasFirstPerson = false;

	// Evacuation（时间轴分段与 HelicopterSystem 共用 HelicopterMotion::MakeTimeline）
	float m_evacSpool = 1.6f;        // 旋翼原地加速（镜头从侧后推近）结束时刻
	float m_evacLiftEnd = 3.4f;      // 垂直离地爬升结束、进入环绕的时刻
	float m_evacOrbitEnd = 12.4f;    // 环绕升高结束、镜头脱离跟拍并原地目送的起始时刻
	float m_evacTotal = 16.4f;       // 过场总时长（与 Helicopter::evacuationSeconds 同步）
	float m_orbitCenterX = 14.0f;    // 环绕中心（与 Helicopter::orbitCenterX/Z 同步）
	float m_orbitCenterZ = 20.0f;
	glm::vec3 m_heliStart{ 0.0f };   // 撤离开始时直升机地面位姿
	glm::vec3 m_heliForward{ 0.0f, 0.0f, 1.0f }; // 机头水平前向
	glm::vec3 m_heliRight{ -1.0f, 0.0f, 0.0f };  // 机头右手侧（观察者方向）
	bool m_detachCaptured = false;
	glm::vec3 m_detachPosition{ 0.0f };
	glm::vec3 m_detachAim{ 0.0f };       // 脱离瞬间的原瞄准点（目送段视线从这里平滑转向直升机）
	glm::vec3 m_detachOutward{ 0.0f };
};

HY_DECLARE_ECS_TYPE(CutsceneSystem, "hy.gameplay.system.Cutscene");
