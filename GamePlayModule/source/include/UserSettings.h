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

	struct RenderSwitchState
	{
		bool bloom = true;
		bool ssr = false;
		bool ssgi = false;
		bool rtr = false;
		bool ddgi = false;
		bool rtgi = false;
		bool volumeLight = false;
		int fxaaMode = 1;   // 0 = None，1 = FXAA Low，2 = FXAA High，3 = SMAA，4 = TAA
	};

	// 在 engine.scene_loaded 处理里、ApplySetting3D 之前调用：把引擎刚加载的场景原始开关记成基线。
	// 基线不持久化；玩家三态覆盖（m_*On）叠加在它上面，得到「玩家请求态」。
	void CaptureSceneRenderBaseline(const NComponentCodec::ModuleHostServices& services);

	// 玩家请求态：场景基线 + 玩家明确选过的开关，未做任何互斥收敛。UI 的勾选与置灰只读这一份。
	RenderSwitchState RequestedRenderSwitches() const;
	// 引擎生效态：在请求态上按 RTR > SSR、RTGI > DDGI > SSGI 收敛，只用于下发给引擎。
	RenderSwitchState EffectiveRenderSwitches() const;

	// 把生效态通过 engine.setting3d.* 立即应用（必须在消息派发上下文里调用）。
	// 引擎只做赋值不做互斥；由这里按生效态写入全部开关，关掉高优先级后低优先级自动恢复生效。
	void ApplySetting3D(const NComponentCodec::ModuleHostServices& services) const;

	int TargetFps() const { return m_targetFps; }
	int MasterVolume() const { return m_masterVolume; }
	int MusicVolume() const { return m_musicVolume; }
	int SfxVolume() const { return m_sfxVolume; }
	float MouseSensitivity() const { return m_mouseSensitivity; }
	int CameraFov() const { return m_cameraFov; }
	int AdsMode() const { return m_adsMode; }   // 0 = 按住右键机瞄，1 = 右键点击切换
	int DisplayMode() const { return m_displayMode; }   // 0 = 窗口化，1 = 全屏（无边框）
	int ResolutionWidth() const { return m_resWidth; }
	int ResolutionHeight() const { return m_resHeight; }

	// 渲染开关三态：-1 = 未设置（沿用场景 RenderOption），0 = 关，1 = 开。
	int BloomOn() const { return m_bloomOn; }
	int SSROn() const { return m_ssrOn; }
	int SSGIOn() const { return m_ssgiOn; }
	int RTROn() const { return m_rtrOn; }
	int DDGIOn() const { return m_ddgiOn; }
	int RTGIOn() const { return m_rtgiOn; }
	int VolumeLightOn() const { return m_volumeLightOn; }
	int FXAAMode() const { return m_fxaaMode; }   // -1 = 未设置（沿用场景），0 = None，1 = FXAA Low，2 = FXAA High，3 = SMAA，4 = TAA

	void SetTargetFps(int fps);
	void SetMasterVolume(int percent);
	void SetMusicVolume(int percent);
	void SetSfxVolume(int percent);
	void SetMouseSensitivity(float sensitivity);
	void SetCameraFov(int fov);
	void SetAdsMode(int mode);
	void SetDisplayMode(int mode);
	void SetResolution(int width, int height);
	// 把显示模式/分辨率请求发给 Game 宿主（窗口与交换链由宿主执行）；Editor 宿主未订阅时忽略。
	void ApplyDisplaySettings(const NComponentCodec::ModuleHostServices& services) const;
	void SetBloomOn(int enabled);
	void SetSSROn(int enabled);
	void SetSSGIOn(int enabled);
	void SetRTROn(int enabled);
	void SetDDGIOn(int enabled);
	void SetRTGIOn(int enabled);
	void SetVolumeLightOn(int enabled);
	void SetFXAAMode(int mode);

private:
	static int ClampOption(int value) { return value < 0 ? -1 : (value > 0 ? 1 : 0); }

	int m_targetFps = 144;
	int m_masterVolume = 80;
	int m_musicVolume = 80;
	int m_sfxVolume = 80;
	float m_mouseSensitivity = 0.08f;  // 0.01 ~ 0.5，对应 Controller::mouseSensitivity（度/鼠标计数）
	int m_cameraFov = 80;              // 60 ~ 110 度，对应主相机 CameraComponent::fov
	int m_adsMode = 0;                 // 0 = 按住右键，1 = 点击切换（新字段追加在末尾，不改已有字段偏移）
	int m_displayMode = 0;             // 0 = 窗口化，1 = 全屏（无边框）
	int m_resWidth = 1600;             // 窗口化预设客户区宽度
	int m_resHeight = 900;             // 窗口化预设客户区高度
	int m_bloomOn = -1;
	int m_ssrOn = -1;
	int m_ssgiOn = -1;
	int m_rtrOn = -1;
	int m_rtgiOn = -1;
	int m_volumeLightOn = -1;
	int m_ddgiOn = -1;
	int m_fxaaMode = -1;   // -1 = 沿用场景 antiAliasingMode，0 = None，1 = FXAA Low，2 = FXAA High，3 = SMAA，4 = TAA

	// 场景原始渲染开关（不持久化）：每次 engine.scene_loaded 从引擎快照重读。
	// 不能把引擎的「生效态」当基线回读，否则被高优先级压掉的低优先级场景值会被永久写成 false。
	bool m_baseBloom = true;
	bool m_baseSsr = false;
	bool m_baseSsgi = false;
	bool m_baseRtr = false;
	bool m_baseDdgi = false;
	bool m_baseRtgi = false;
	bool m_baseVolumeLight = false;
	int m_baseFxaaMode = 1;   // 场景 antiAliasingMode（0 = None，1 = FXAA Low，2 = FXAA High，3 = SMAA，4 = TAA）
};

UserSettings& GetUserSettings();
