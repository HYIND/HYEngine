#pragma once

#include <tchar.h>

namespace NComponentCodec { struct ModuleHostServices; }

class UserSettings
{
public:
	static constexpr const TCHAR* DefaultPath = _T("./HYOption.ini");

	void Load(const TCHAR* path = DefaultPath);
	bool Save(const TCHAR* path = DefaultPath) const;

	// 把音量/帧率等引擎侧设置 Post 成 engine.settings.*，引擎下一次派发时生效。
	// 鼠标灵敏度与相机 FOV 属于玩法侧，由 PlayerFactory / UiRouter 直接读这里并应用到实体。
	void Apply(const NComponentCodec::ModuleHostServices& services) const;

	int TargetFps() const { return m_targetFps; }
	int MasterVolume() const { return m_masterVolume; }
	int MusicVolume() const { return m_musicVolume; }
	int SfxVolume() const { return m_sfxVolume; }
	float MouseSensitivity() const { return m_mouseSensitivity; }
	int CameraFov() const { return m_cameraFov; }

	void SetTargetFps(int fps);
	void SetMasterVolume(int percent);
	void SetMusicVolume(int percent);
	void SetSfxVolume(int percent);
	void SetMouseSensitivity(float sensitivity);
	void SetCameraFov(int fov);

private:
	int m_targetFps = 144;
	int m_masterVolume = 80;
	int m_musicVolume = 80;
	int m_sfxVolume = 80;
	float m_mouseSensitivity = 0.08f;  // 0.01 ~ 0.5，对应 Controller::mouseSensitivity（度/鼠标计数）
	int m_cameraFov = 80;              // 60 ~ 110 度，对应主相机 CameraComponent::fov
};

UserSettings& GetUserSettings();
