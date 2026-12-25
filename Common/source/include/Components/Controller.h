#pragma once

#include "ECSCore/IComponent.h"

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

		yaw = newYaw;
		pitch = newPitch;
	}
};

HY_DECLARE_ECS_TYPE(Controller, "engine.controller");
