#pragma once

#include "ECSCore/IComponent.h"

#include <algorithm>
#include <cmath>

// 控制器组件
struct Controller :public IComponent
{
	// 前后方向
	enum class ForwardBackward : int {
		NONE = 0,
		FORWARD,
		BACKWARD
	};

	// 左右方向
	enum class LeftRight : int {
		NONE = 0,
		LEFT,
		RIGHT
	};

	// 垂直方向
	enum class UpDown : int {
		NONE = 0,
		UP,
		DOWN
	};

	ForwardBackward forwardBackward = ForwardBackward::NONE;  // 前后
	LeftRight leftRight = LeftRight::NONE;                    // 左右
	UpDown upDown = UpDown::NONE;

	// 旋转（视角转向）
	float yaw = 90.0f;      // 水平旋转增量（鼠标）
	float pitch = 0.0f;     // 垂直旋转增量（鼠标）
	float mouseSensitivity = 0.8f;

	// 后坐力模型：开火只累加目标偏移（recoilTarget*），WeaponSystem 每帧把实际偏移
	// （recoilPitchRecovery / recoilYawRecovery）平滑追向目标，玩家反向拉视角时抵消欠账。
	float recoilPitchRecovery = 0.0f;	// 当前已施加到 pitch 的后坐偏移（度），也是待回正量
	float recoilYawRecovery = 0.0f;		// 当前已施加到 yaw 的后坐偏移（度）
	float recoilTargetPitch = 0.0f;		// 垂直后坐目标偏移（度）
	float recoilTargetYaw = 0.0f;		// 水平后坐目标偏移（度）
	float recoilIdleTime = 0.0f;		// 距上次开火的时间（秒），用于停火延迟回正

	// 攻击 / 移动意图
	bool wantToFire = false;	// 是否想射击
	bool wantToJump = false;	// 是否想跳跃
	bool wantToReload = false;	// 是否想换弹
	bool wantToSprint = false;	// 是否按住 Shift 跑动

	int numberPress = -1;

	void setForwardBackward(ForwardBackward value) { forwardBackward = value; }
	void setLeftRight(LeftRight value) { leftRight = value; }
	void setUpDown(UpDown value) { upDown = value; }
	void setWantToFire(bool enabled) { wantToFire = enabled; }
	void setWantToJump(bool enabled) { wantToJump = enabled; }
	void setWantToReload(bool enabled) { wantToReload = enabled; }
	void setWantToSprint(bool enabled) { wantToSprint = enabled; }
	void setNumberPress(int number) { numberPress = number; }

	bool getWantToForWard() const { return forwardBackward == ForwardBackward::FORWARD; }
	bool getWantToBackWard() const { return forwardBackward == ForwardBackward::BACKWARD; }
	bool getWantToLeft() const { return leftRight == LeftRight::LEFT; }
	bool getWantToRight() const { return leftRight == LeftRight::RIGHT; }
	bool getWantToUp() const { return upDown == UpDown::UP; }
	bool getWantToDown() const { return upDown == UpDown::DOWN; }
	bool getWantToFire() const { return wantToFire; }
	bool getWantToJump() const { return wantToJump; }
	bool getWantToReload() const { return wantToReload; }
	bool getWantToSprint() const { return wantToSprint; }
	int getNumberPress() const { return numberPress; }

	void addMouseDelta(float mouseDeltaX, float mouseDeltaY)
	{
		float newYaw = yaw + mouseDeltaX * mouseSensitivity;
		float newPitch = pitch - mouseDeltaY * mouseSensitivity;

		if (newPitch > 89.0f)
			newPitch = 89.0f;
		if (newPitch < -89.0f)
			newPitch = -89.0f;

		// 手动反向压枪时先抵消尚未回正的后坐偏移/目标（避免自动回正再叠一层压过头）：
		// applied 与 offset 反向才抵消，同向移动（继续抬/继续偏）不动欠账。
		const float appliedPitch = newPitch - pitch;
		compensateRecoil(appliedPitch, recoilPitchRecovery, recoilTargetPitch);
		const float appliedYaw = newYaw - yaw;
		compensateRecoil(appliedYaw, recoilYawRecovery, recoilTargetYaw);

		yaw = newYaw;
		pitch = newPitch;
	}

private:
	// 玩家往某轴的反方向拉视角时，按实际拉到量抵消后坐偏移和剩余目标（不越过 0）
	static void compensateRecoil(float applied, float& offset, float& target)
	{
		if (applied == 0.0f || offset == 0.0f || applied * offset > 0.0f)
			return;
		const float amount = (std::min)(std::abs(applied), std::abs(offset));
		const float sign = offset > 0.0f ? 1.0f : -1.0f;
		offset -= sign * amount;
		if (target > 0.0f)
			target = (std::max)(0.0f, target - amount);
		else if (target < 0.0f)
			target = (std::min)(0.0f, target + amount);
	}
};

HY_DECLARE_ECS_TYPE(Controller, "engine.controller");
