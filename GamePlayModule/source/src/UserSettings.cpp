#include "UserSettings.h"

#include <algorithm>
#include <cmath>

#include <windows.h>
#include <tchar.h>

#include "SceneCodec/ModuleHostServices.h"
#include "UI/EngineCommands.h"
#include "Helper/AudioTool.h"

#include <nlohmann/json.hpp>

namespace
{
	int ReadInt(const TCHAR* path, const TCHAR* section, const TCHAR* key, int fallback)
	{
		return static_cast<int>(::GetPrivateProfileInt(section, key, fallback, path));
	}

	bool WriteInt(const TCHAR* path, const TCHAR* section, const TCHAR* key, int value)
	{
		// 用 TCHAR 版本的写入口，和读入口对称；数字先格式化成 TCHAR 缓冲。
		TCHAR text[16] = {};
		_stprintf_s(text, _T("%d"), value);
		return ::WritePrivateProfileString(section, key, text, path) != 0;
	}

	// 渲染开关用三态：-1 表示 INI 里没有这一项，沿用场景自身的 RenderOption。
	int ReadOption(const TCHAR* path, const TCHAR* key)
	{
		return std::clamp(ReadInt(path, _T("Video"), key, -1), -1, 1);
	}

	// 写回 -1 时直接删键，保证"未设置"和"显式关闭"在 INI 里可区分。
	bool WriteOption(const TCHAR* path, const TCHAR* key, int value)
	{
		if (value < 0)
			return ::WritePrivateProfileString(_T("Video"), key, nullptr, path) != 0;
		return WriteInt(path, _T("Video"), key, value);
	}

	// 抗锯齿模式：-1 = 未设置（沿用场景 antiAliasingMode），0 = None，1 = FXAA Low，2 = FXAA High，3 = SMAA，4 = TAA。
	int ReadModeOption(const TCHAR* path, const TCHAR* key)
	{
		return std::clamp(ReadInt(path, _T("Video"), key, -1), -1, 4);
	}

	// 写回 -1 时删除键，和开关三态保持一致。
	bool WriteModeOption(const TCHAR* path, const TCHAR* key, int value)
	{
		if (value < 0)
			return ::WritePrivateProfileString(_T("Video"), key, nullptr, path) != 0;
		return WriteInt(path, _T("Video"), key, std::clamp(value, 0, 4));
	}
}

void UserSettings::Load(const TCHAR* path)
{
	m_targetFps = std::clamp(ReadInt(path, _T("Video"), _T("FPS"), 144), 0, 500);
	m_masterVolume = std::clamp(ReadInt(path, _T("Audio"), _T("MasterVolume"), 80), 0, 100);
	m_musicVolume = std::clamp(ReadInt(path, _T("Audio"), _T("MusicVolume"), 80), 0, 100);
	m_sfxVolume = std::clamp(ReadInt(path, _T("Audio"), _T("SFXVolume"), 80), 0, 100);
	// 灵敏度按百分数存整数（8 = 0.08），避免额外依赖浮点 INI 写法
	m_mouseSensitivity = std::clamp(ReadInt(path, _T("Game"), _T("MouseSensitivity"), 8), 1, 50) / 100.0f;
	m_cameraFov = std::clamp(ReadInt(path, _T("Game"), _T("CameraFov"), 80), 60, 110);
	m_adsMode = std::clamp(ReadInt(path, _T("Game"), _T("AdsMode"), 0), 0, 1);
	m_displayMode = std::clamp(ReadInt(path, _T("Video"), _T("DisplayMode"), 0), 0, 1);
	m_resWidth = std::clamp(ReadInt(path, _T("Video"), _T("ResWidth"), 1600), 640, 3840);
	m_resHeight = std::clamp(ReadInt(path, _T("Video"), _T("ResHeight"), 900), 360, 2160);
	m_bloomOn = ReadOption(path, _T("BloomOn"));
	m_ssrOn = ReadOption(path, _T("SSROn"));
	m_ssgiOn = ReadOption(path, _T("SSGIOn"));
	m_rtrOn = ReadOption(path, _T("RTROn"));
	m_rtgiOn = ReadOption(path, _T("RTGIOn"));
	m_volumeLightOn = ReadOption(path, _T("VolumeLightOn"));
	m_ddgiOn = ReadOption(path, _T("DDGIOn"));
	// 抗锯齿模式：优先读 FXAAMode（-1/0/1/2/3/4）；旧版只有 FXAAOn（-1/0/1），按 1 = FXAA Low 兼容。
	// -2 仅作为"键不存在"的哨兵，不写回。
	const int fxaaMode = ReadInt(path, _T("Video"), _T("FXAAMode"), -2);
	m_fxaaMode = (fxaaMode != -2) ? std::clamp(fxaaMode, -1, 4) : ReadOption(path, _T("FXAAOn"));
}

bool UserSettings::Save(const TCHAR* path) const
{
	// 四条都写：漏一条就会留下"界面上是 30、文件里还是 80"的状态。
	bool ok = WriteInt(path, _T("Video"), _T("FPS"), m_targetFps);
	ok = WriteInt(path, _T("Audio"), _T("MasterVolume"), m_masterVolume) && ok;
	ok = WriteInt(path, _T("Audio"), _T("MusicVolume"), m_musicVolume) && ok;
	ok = WriteInt(path, _T("Audio"), _T("SFXVolume"), m_sfxVolume) && ok;
	ok = WriteInt(path, _T("Game"), _T("MouseSensitivity"), static_cast<int>(std::lround(m_mouseSensitivity * 100.0f))) && ok;
	ok = WriteInt(path, _T("Game"), _T("CameraFov"), m_cameraFov) && ok;
	ok = WriteInt(path, _T("Game"), _T("AdsMode"), m_adsMode) && ok;
	ok = WriteInt(path, _T("Video"), _T("DisplayMode"), m_displayMode) && ok;
	ok = WriteInt(path, _T("Video"), _T("ResWidth"), m_resWidth) && ok;
	ok = WriteInt(path, _T("Video"), _T("ResHeight"), m_resHeight) && ok;
	ok = WriteOption(path, _T("BloomOn"), m_bloomOn) && ok;
	ok = WriteOption(path, _T("SSROn"), m_ssrOn) && ok;
	ok = WriteOption(path, _T("SSGIOn"), m_ssgiOn) && ok;
	ok = WriteOption(path, _T("RTROn"), m_rtrOn) && ok;
	ok = WriteOption(path, _T("RTGIOn"), m_rtgiOn) && ok;
	ok = WriteOption(path, _T("VolumeLightOn"), m_volumeLightOn) && ok;
	ok = WriteOption(path, _T("DDGIOn"), m_ddgiOn) && ok;
	ok = WriteModeOption(path, _T("FXAAMode"), m_fxaaMode) && ok;
	// 旧键 FXAAOn 不再使用，删除以免下次读回旧三态；FXAAMode 为 -1 时只靠删掉旧键来回到"沿用场景"
	ok = ::WritePrivateProfileString(_T("Video"), _T("FXAAOn"), nullptr, path) != 0 && ok;
	return ok;
}

void UserSettings::Apply(const NComponentCodec::ModuleHostServices& services) const
{
	const UI::Message fps = UI::EngineCommands::MakeTargetFps(m_targetFps);
	const UI::Message master = UI::EngineCommands::MakeMasterVolume(m_masterVolume);
	const UI::Message music = UI::EngineCommands::MakeChannelVolume(uint32_t(AudioChannelDef::BGM_Channel), m_musicVolume);
	const UI::Message sfx = UI::EngineCommands::MakeChannelVolume(uint32_t(AudioChannelDef::SoundEffects_Channel), m_sfxVolume);
	services.Post(fps);
	services.Post(master);
	services.Post(music);
	services.Post(sfx);
}

void UserSettings::SetTargetFps(int fps)
{
	m_targetFps = std::clamp(fps, 0, 500);
}

void UserSettings::SetMasterVolume(int percent)
{
	m_masterVolume = std::clamp(percent, 0, 100);
}

void UserSettings::SetMusicVolume(int percent)
{
	m_musicVolume = std::clamp(percent, 0, 100);
}

void UserSettings::SetSfxVolume(int percent)
{
	m_sfxVolume = std::clamp(percent, 0, 100);
}

void UserSettings::SetMouseSensitivity(float sensitivity)
{
	m_mouseSensitivity = std::clamp(sensitivity, 0.01f, 0.5f);
}

void UserSettings::SetCameraFov(int fov)
{
	m_cameraFov = std::clamp(fov, 60, 110);
}

void UserSettings::SetAdsMode(int mode)
{
	m_adsMode = std::clamp(mode, 0, 1);
}

void UserSettings::SetDisplayMode(int mode)
{
	m_displayMode = std::clamp(mode, 0, 1);
}

void UserSettings::SetResolution(int width, int height)
{
	m_resWidth = std::clamp(width, 640, 3840);
	m_resHeight = std::clamp(height, 360, 2160);
}


void UserSettings::ApplyDisplaySettings(const NComponentCodec::ModuleHostServices& services) const
{
	// 经过引擎消息总线转交 Game 宿主；Editor 宿主未订阅该 topic 时不会有任何副作用。
	UI::Message message;
	message.topic = "host.display_settings";
	message.Set("mode", m_displayMode);
	message.Set("width", m_resWidth);
	message.Set("height", m_resHeight);
	services.Post(message);
}

void UserSettings::SetBloomOn(int enabled) { m_bloomOn = ClampOption(enabled); }
void UserSettings::SetSSROn(int enabled) { m_ssrOn = ClampOption(enabled); }
void UserSettings::SetSSGIOn(int enabled) { m_ssgiOn = ClampOption(enabled); }
void UserSettings::SetRTROn(int enabled) { m_rtrOn = ClampOption(enabled); }
void UserSettings::SetDDGIOn(int enabled) { m_ddgiOn = ClampOption(enabled); }
void UserSettings::SetRTGIOn(int enabled) { m_rtgiOn = ClampOption(enabled); }
void UserSettings::SetVolumeLightOn(int enabled) { m_volumeLightOn = ClampOption(enabled); }
void UserSettings::SetFXAAMode(int mode) { m_fxaaMode = std::clamp(mode, 0, 4); }

void UserSettings::CaptureSceneRenderBaseline(const NComponentCodec::ModuleHostServices& services)
{
	// 此刻引擎刚 ApplySceneRenderOption 完，快照就是场景自身原始开关。
	UI::Message dest;
	if (!services.Send(UI::EngineCommands::MakeSetting3DGet(), dest))
		return;

	const nlohmann::json snapshot = nlohmann::json::parse(dest.GetText("json"), nullptr, false);
	const auto flags = snapshot.is_object() ? snapshot.find("flags") : snapshot.end();
	if (flags == snapshot.end() || !flags->is_object())
		return;

	auto readBool = [](const nlohmann::json& object, const char* key, bool fallback)
	{
		const auto it = object.find(key);
		return it != object.end() && it->is_boolean() ? it->get<bool>() : fallback;
	};
	m_baseBloom = readBool(*flags, "bloomOn", m_baseBloom);
	m_baseSsr = readBool(*flags, "ssrOn", m_baseSsr);
	m_baseSsgi = readBool(*flags, "ssgiOn", m_baseSsgi);
	m_baseRtr = readBool(*flags, "rayTraceReflectOn", m_baseRtr);
	m_baseDdgi = readBool(*flags, "ddgiOn", m_baseDdgi);
	m_baseRtgi = readBool(*flags, "rayTraceGIOn", m_baseRtgi);

	// 抗锯齿是顶层枚举：0 = None，1 = FXAA Low，2 = FXAA High，3 = SMAA，4 = TAA；旧快照没有该字段时沿用当前基线。
	const auto aa = snapshot.find("antiAliasingMode");
	if (aa != snapshot.end() && (aa->is_number_integer() || aa->is_number_unsigned()))
	{
		m_baseFxaaMode = aa->is_number_unsigned()
			? std::clamp(static_cast<int>(aa->get<uint32_t>()), 0, 4)
			: std::clamp(aa->get<int>(), 0, 4);
	}

	const auto fog = snapshot.find("exponentialHeightFogParams");
	if (fog != snapshot.end() && fog->is_object())
		m_baseVolumeLight = readBool(*fog, "volumeFogOn", m_baseVolumeLight);
}

UserSettings::RenderSwitchState UserSettings::RequestedRenderSwitches() const
{
	RenderSwitchState state;
	state.bloom = m_baseBloom;
	state.ssr = m_baseSsr;
	state.ssgi = m_baseSsgi;
	state.rtr = m_baseRtr;
	state.ddgi = m_baseDdgi;
	state.rtgi = m_baseRtgi;
	state.volumeLight = m_baseVolumeLight;
	state.fxaaMode = m_baseFxaaMode;

	// 玩家明确选过（0/1）才覆盖场景基线；-1 沿用场景原值。
	if (m_bloomOn >= 0) state.bloom = m_bloomOn != 0;
	if (m_ssrOn >= 0) state.ssr = m_ssrOn != 0;
	if (m_ssgiOn >= 0) state.ssgi = m_ssgiOn != 0;
	if (m_rtrOn >= 0) state.rtr = m_rtrOn != 0;
	if (m_ddgiOn >= 0) state.ddgi = m_ddgiOn != 0;
	if (m_rtgiOn >= 0) state.rtgi = m_rtgiOn != 0;
	if (m_volumeLightOn >= 0) state.volumeLight = m_volumeLightOn != 0;
	if (m_fxaaMode >= 0) state.fxaaMode = std::clamp(m_fxaaMode, 0, 4);
	return state;
}

UserSettings::RenderSwitchState UserSettings::EffectiveRenderSwitches() const
{
	RenderSwitchState state = RequestedRenderSwitches();
	// 互斥收敛只发生在生效态：反射 RTR > SSR，间接光 RTGI > DDGI > SSGI。
	// 请求态里的低优先级勾选保持原样，因此关掉高优先级后会自动重新生效。
	state.ssr = state.ssr && !state.rtr;
	state.ddgi = state.ddgi && !state.rtgi;
	state.ssgi = state.ssgi && !state.rtgi && !state.ddgi;
	return state;
}

void UserSettings::ApplySetting3D(const NComponentCodec::ModuleHostServices& services) const
{
	const RenderSwitchState effective = EffectiveRenderSwitches();
	auto applyFlag = [&services](const char* topic, bool enabled)
	{
		services.Send(UI::EngineCommands::MakeSetting3DFlag(topic, enabled));
	};
	// 全部写入生效态，不依赖引擎快照回读，避免上一次收敛结果被当成场景基线。
	applyFlag(UI::EngineCommands::Setting3DBloomOn, effective.bloom);
	applyFlag(UI::EngineCommands::Setting3DSSROn, effective.ssr);
	applyFlag(UI::EngineCommands::Setting3DRTROn, effective.rtr);
	applyFlag(UI::EngineCommands::Setting3DSSGIOn, effective.ssgi);
	applyFlag(UI::EngineCommands::Setting3DDDGION, effective.ddgi);
	applyFlag(UI::EngineCommands::Setting3DRTGION, effective.rtgi);
	applyFlag(UI::EngineCommands::Setting3DVolumeLightOn, effective.volumeLight);

	// 抗锯齿是枚举模式：0 = None（关闭），1 = FXAA Low，2 = FXAA High，3 = SMAA，4 = TAA。
	services.Send(UI::EngineCommands::MakeSetting3DAntiAliasingMode(std::clamp(effective.fxaaMode, 0, 4)));
}

UserSettings& GetUserSettings()
{
	static UserSettings settings;
	return settings;
}
