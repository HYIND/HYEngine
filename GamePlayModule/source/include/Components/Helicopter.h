#pragma once

#include "ECSCore/IComponent.h"

#include <algorithm>

// 撤离直升机（挂在机身根实体上）。机身模型、主旋翼、尾桨是三个 StaticModel 实体，
// 旋翼作为机身的子实体挂在各自的旋转轴心处；本组件只放可配置的飞行/撤离参数。
//
// 撤离过场时间轴（总时长 = evacuationSeconds）：
//   1) spoolSeconds  原地加速旋翼，机身不动；
//   2) liftSeconds   垂直离地爬升到 liftHeight（同时机头转向环绕起始航向）；
//   3) orbitSeconds  绕 (orbitCenterX, orbitCenterZ) 环绕 orbitTurns 圈并继续升高 orbitClimb，
//                    半径由「停机位到中心的水平距离」渐扩到 orbitRadiusEnd，机身向心压坡度；
//   4) 剩余时间（evacuationSeconds - 前三段） 沿环绕末端的切线方向加速飞远 departDistance 米、
//                    同时再升高 departClimb；过场镜头在最后这一段原地目送（默认 4 秒）。
struct Helicopter : public IComponent
{
	float triggerRadius = 5.0f;       // 玩家与机身的水平距离进入该值即触发登机撤离
	float idleRotorSpeed = 2.5f;      // 待机（非撤离阶段）旋翼角速度，rad/s
	float takeoffRotorSpeed = 30.0f;  // 起飞旋翼角速度，rad/s
	float spoolSeconds = 1.6f;        // 进入撤离后旋翼从待机加速到起飞转速的时间（同时镜头推近）
	float liftSeconds = 1.8f;         // 垂直离地爬升阶段时长（秒）
	float liftHeight = 15.0f;         // 垂直离地爬升达到的高度（米）
	float orbitCenterX = 14.0f;       // 环绕中心（cyber_street 场景中心）世界 X
	float orbitCenterZ = 20.0f;       // 环绕中心世界 Z
	float orbitSeconds = 9.0f;        // 环绕升高阶段时长（秒）
	float orbitTurns = -0.85f;        // 环绕圈数：负值 = 从停机位先向东南、经东/南/西/北绕行；正值反向
	float orbitRadiusEnd = 26.0f;     // 环绕结束时离中心的水平半径（起始半径 = 停机位到中心的水平距离）
	float orbitClimb = 26.0f;         // 环绕期间在 liftHeight 之上继续升高的高度（米）
	float bankAngle = 14.0f;          // 环绕时的最大向心坡度（度），0 = 不压坡度
	float departDistance = 100.0f;    // 环绕结束后沿切线飞离的水平距离（米）
	float departClimb = 8.0f;         // 飞离过程中继续升高的高度（米）
	float evacuationSeconds = 16.4f;  // 撤离过场总时长（秒）：默认 = 1.6 + 1.8 + 9.0 + 4.0（最后 4 秒目送）
};

// 旋翼（挂在旋翼子实体上，实体原点 = 旋翼轴心；模型网格本身绕原点建）。
struct HelicopterRotor : public IComponent
{
	int axis = 1;             // 本地自转轴：0 = X，1 = Y，2 = Z（主旋翼一般 Y，尾桨一般 X）
	float direction = 1.0f;   // 转向：+1 或 -1
	float speedScale = 1.0f;  // 相对机身旋翼转速的倍率（尾桨一般 2~4）
};

// 撤离时间轴与缓动曲线（HelicopterSystem 驱动飞行、CutsceneSystem 驱动镜头，必须共用同一套分段）。
namespace HelicopterMotion
{
	inline float Smooth01(float t)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	inline float DegToRad(float degrees)
	{
		return degrees * 0.01745329251994329577f;
	}

	struct Timeline
	{
		float spool = 0.0f;
		float lift = 0.0f;
		float orbit = 0.0f;
		float depart = 0.0f;
		float total = 0.0f;
	};

	// 前三段时长受参数约束，飞离（目送）取总时长减去前三段，保证总时长恒等于 evacuationSeconds。
	inline Timeline MakeTimeline(const Helicopter& config)
	{
		Timeline timeline;
		timeline.total = std::max(0.5f, config.evacuationSeconds);
		timeline.spool = std::clamp(config.spoolSeconds, 0.0f, std::max(0.0f, timeline.total - 0.4f));
		timeline.lift = std::clamp(config.liftSeconds, 0.05f, std::max(0.05f, timeline.total - timeline.spool - 0.3f));
		timeline.orbit = std::clamp(config.orbitSeconds, 0.05f, std::max(0.05f, timeline.total - timeline.spool - timeline.lift - 0.2f));
		timeline.depart = std::max(0.05f, timeline.total - timeline.spool - timeline.lift - timeline.orbit);
		return timeline;
	}
}

HY_DECLARE_ECS_TYPE(Helicopter, "gameplay.helicopter");
HY_DECLARE_ECS_TYPE(HelicopterRotor, "gameplay.helicopter_rotor");
