
#include "stdafx.h"
#include "RenderProcess.h"
#include "Manager/GraphicsContextManager.h"

#include "GameEngine.h"
#include "Input/EngineKey.h"
#include "UI/UiTypes.h"

#include "GeneralManager/RenderManager.h"
#include "GeneralManager/FocusManager.h"
#include "GeneralManager/WindowHandleManager.h"
#include "UI/MessageBus.h"

#include "BusyLoaderDialog.h"

#include <algorithm>
#include <cmath>
#include <mutex>

#define MAX_LOADSTRING 100

WCHAR szTitle[MAX_LOADSTRING] = L"HyTestGame";  // 标题栏文本
WCHAR szWindowClass[MAX_LOADSTRING];            // 主窗口类名



bool ShowConsole = false;

// 创建并重定向控制台
bool CreateDebugConsole(const wchar_t* title = L"TankWar Debug Console") {
	// 1. 检查是否已有关联的控制台
	if (AttachConsole(ATTACH_PARENT_PROCESS)) {
		// 已经附加到父进程的控制台（比如从命令行启动）
		printf("Attached to parent console\n");
	}
	else {
		// 2. 创建新的控制台
		if (!AllocConsole()) {
			DWORD err = GetLastError();
			if (err == ERROR_ACCESS_DENIED) {
				// 已经有关联的控制台
				printf("Console already allocated\n");
			}
			else {
				printf("Failed to allocate console: %lu\n", err);
				return false;
			}
		}
	}

	// 3. 设置控制台标题
	SetConsoleTitleW(title);

	// 4. 获取标准输出句柄
	HANDLE hOutput = GetStdHandle(STD_OUTPUT_HANDLE);
	if (hOutput == INVALID_HANDLE_VALUE) {
		printf("Failed to get stdout handle\n");
		return false;
	}

	// 5. 获取控制台屏幕缓冲区信息
	CONSOLE_SCREEN_BUFFER_INFO csbi;
	GetConsoleScreenBufferInfo(hOutput, &csbi);

	// 6. 设置控制台窗口大小和缓冲区大小
	SMALL_RECT rect = { 0, 0, 120, 900 };  // 宽度120字符，高度900行
	SetConsoleWindowInfo(hOutput, TRUE, &rect);

	COORD size = { 120, 1000 };  // 缓冲区比窗口稍大，支持滚动
	SetConsoleScreenBufferSize(hOutput, size);

	// 7. 关键步骤：重定向 C 运行时标准输入输出
	// 保存原来的标准输出
	int originalStdout = _dup(_fileno(stdout));
	int originalStderr = _dup(_fileno(stderr));
	int originalStdin = _dup(_fileno(stdin));

	// 重定向到控制台
	FILE* fp;
	freopen_s(&fp, "CONOUT$", "w", stdout);
	freopen_s(&fp, "CONOUT$", "w", stderr);
	freopen_s(&fp, "CONIN$", "r", stdin);

	// 8. 同步 C++ 标准流
	std::ios::sync_with_stdio();

	// 9. 清除缓冲区并测试输出
	std::cout.clear();
	std::cin.clear();
	std::cerr.clear();
	std::clog.clear();

	// 10. 设置控制台编码（支持中文）
	SetConsoleOutputCP(CP_UTF8);
	SetConsoleCP(CP_UTF8);

	// 11. 测试输出
	printf("========================================\n");
	printf("        Debug Console Started\n");
	printf("========================================\n");
	printf("This is a test message\n");
	printf("中文测试 Chinese Test\n");
	printf("========================================\n");
	fflush(stdout);

	return true;
}

// 此代码模块中包含的函数的前向声明:
ATOM                MyRegisterClass(HINSTANCE hInstance);
BOOL                InitInstance(HINSTANCE, int);
LRESULT CALLBACK    WndProc(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK    Pause(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK    Return(HWND, UINT, WPARAM, LPARAM);
BOOL CALLBACK GetID_Proc(HWND, UINT, WPARAM, LPARAM);

namespace { void SyncInputViewport(HWND hWnd); }
namespace MouseCapture { void RefreshClip(HWND hWnd); }

// 显示模式与分辨率：仅 Game 宿主负责执行，引擎侧 Renderer 已有完整的 ResizeRenderTarget。
// 模式 0 = 窗口化（按预设档位），1 = 全屏（WS_POPUP 无边框，跟随显示器原生分辨率，不置顶）。
namespace DisplaySettings
{
	enum Mode : int
	{
		Windowed = 0,
		BorderlessFullscreen = 1,
	};

	constexpr const wchar_t* kIniPath = L"./HYOption.ini";
	constexpr const char* kMessageTopic = "host.display_settings";

	struct Config
	{
		int mode = Windowed;
		int width = 1600;
		int height = 900;
	};

	Config s_current;
	std::mutex s_requestMutex;
	Config s_pending;
	bool s_hasPending = false;

	Config LoadFromFile()
	{
		Config cfg;
		cfg.mode = ::GetPrivateProfileIntW(L"Video", L"DisplayMode", Windowed, kIniPath) == BorderlessFullscreen
			? BorderlessFullscreen : Windowed;
		cfg.width = std::clamp(static_cast<int>(::GetPrivateProfileIntW(L"Video", L"ResWidth", 1600, kIniPath)), 640, 3840);
		cfg.height = std::clamp(static_cast<int>(::GetPrivateProfileIntW(L"Video", L"ResHeight", 900, kIniPath)), 360, 2160);
		// 换屏后旧配置可能大于当前桌面或与新屏宽高比不符：整体回退到桌面原生，避免画面拉伸或开到屏幕外
		MONITORINFOEXW monitorInfo{};
		monitorInfo.cbSize = sizeof(monitorInfo);
		if (::GetMonitorInfoW(::MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &monitorInfo))
		{
			DEVMODEW dm{};
			dm.dmSize = sizeof(dm);
			if (::EnumDisplaySettingsW(monitorInfo.szDevice, ENUM_CURRENT_SETTINGS, &dm))
			{
				const int nativeW = static_cast<int>(dm.dmPelsWidth);
				const int nativeH = static_cast<int>(dm.dmPelsHeight);
				const float savedAspect = static_cast<float>(cfg.width) / static_cast<float>(cfg.height);
				const float nativeAspect = static_cast<float>(nativeW) / static_cast<float>(nativeH);
				if (cfg.width > nativeW || cfg.height > nativeH
					|| std::abs(savedAspect - nativeAspect) / nativeAspect > 0.02f)
				{
					cfg.width = nativeW;
					cfg.height = nativeH;
				}
			}
		}
		return cfg;
	}

	void SetCurrent(const Config& cfg) { s_current = cfg; }

	DWORD StyleForMode(int mode)
	{
		if (mode == BorderlessFullscreen)
			return WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN;
		return WS_VISIBLE | (WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX)) | WS_CLIPCHILDREN;
	}

	DWORD ExStyleForMode(int)
	{
		// WS_EX_APPWINDOW：无边框全屏下保留任务栏按钮与 Alt-Tab；刻意不设 WS_EX_TOPMOST。
		return WS_EX_APPWINDOW;
	}

	MONITORINFO GetMonitor(HWND hWnd)
	{
		MONITORINFO info{};
		info.cbSize = sizeof(info);
		HMONITOR monitor = hWnd
			? ::MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST)
			: ::MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
		::GetMonitorInfoW(monitor, &info);
		return info;
	}

	void ComputeWindowRect(HWND hWnd, int mode, int reqWidth, int reqHeight,
		int& outX, int& outY, int& outOuterW, int& outOuterH,
		int& outClientW, int& outClientH)
	{
		const MONITORINFO monitor = GetMonitor(hWnd);
		const DWORD style = StyleForMode(mode);
		const DWORD exStyle = ExStyleForMode(mode);

		if (mode == BorderlessFullscreen)
		{
			outClientW = monitor.rcMonitor.right - monitor.rcMonitor.left;
			outClientH = monitor.rcMonitor.bottom - monitor.rcMonitor.top;
			outX = monitor.rcMonitor.left;
			outY = monitor.rcMonitor.top;
			outOuterW = outClientW;   // WS_POPUP 无边框，外框 = 客户区
			outOuterH = outClientH;
		}
		else
		{
			outClientW = reqWidth;
			outClientH = reqHeight;
			RECT rect{ 0, 0, outClientW, outClientH };
			::AdjustWindowRectEx(&rect, style, FALSE, exStyle);
			outOuterW = rect.right - rect.left;
			outOuterH = rect.bottom - rect.top;
			const int workW = monitor.rcWork.right - monitor.rcWork.left;
			const int workH = monitor.rcWork.bottom - monitor.rcWork.top;
			// 档位大于工作区时保证标题栏不被顶出屏幕，尺寸本身不变（三处渲染尺寸仍严格一致）
			outX = std::max(monitor.rcMonitor.left, monitor.rcWork.left + (workW - outOuterW) / 2);
			outY = std::max(monitor.rcMonitor.top, monitor.rcWork.top + (workH - outOuterH) / 2);
		}
	}

	void Request(int mode, int width, int height)
	{
		std::lock_guard<std::mutex> lock(s_requestMutex);
		s_pending.mode = (mode == BorderlessFullscreen) ? BorderlessFullscreen : Windowed;
		s_pending.width = std::clamp(width, 640, 3840);
		s_pending.height = std::clamp(height, 360, 2160);
		s_hasPending = true;
	}

	bool Take(Config& out)
	{
		std::lock_guard<std::mutex> lock(s_requestMutex);
		if (!s_hasPending)
			return false;
		out = s_pending;
		s_hasPending = false;
		return true;
	}

	void RegisterMessageHandler()
	{
		GameEngine::Instance().Runtime().GetMessageBus().Register(
			"GameHost", kMessageTopic,
			[](const UI::Message& message, UI::Message&, World&)
			{
				Request(static_cast<int>(message.GetInteger("mode", Windowed)),
					static_cast<int>(message.GetInteger("width", 1600)),
					static_cast<int>(message.GetInteger("height", 900)));
			});
	}

	// UI 线程调用：窗口样式/尺寸 → 交换链 → 共享纹理 → Vulkan 渲染目标，四处严格同尺寸。
	bool Apply(HWND hWnd, int mode, int width, int height)
	{
		if (!hWnd || !GameEngine::Instance().IsInitialized())
			return false;
		auto* renderer = GameEngine::Instance().Runtime().GetRenderer();
		auto bridge = RenderManager::Instance()->getVulkanBridge();
		if (!renderer || !bridge || !renderer->HasRenderer())
			return false;

		int x = 0, y = 0, outerW = 0, outerH = 0, clientW = 0, clientH = 0;
		ComputeWindowRect(hWnd, mode, width, height, x, y, outerW, outerH, clientW, clientH);

		RECT currentRect{};
		::GetClientRect(hWnd, &currentRect);
		if (s_current.mode == mode
			&& (currentRect.right - currentRect.left) == clientW
			&& (currentRect.bottom - currentRect.top) == clientH)
			return true;

		// 停住出图桥，确保 ResizeBuffers / 共享纹理重建期间没有线程在读取它们
		PausePresentScope pause;

		::SetWindowLongPtrW(hWnd, GWL_STYLE, static_cast<LONG_PTR>(StyleForMode(mode)));
		::SetWindowLongPtrW(hWnd, GWL_EXSTYLE, static_cast<LONG_PTR>(ExStyleForMode(mode)));
		::SetWindowPos(hWnd, HWND_NOTOPMOST, x, y, outerW, outerH, SWP_FRAMECHANGED | SWP_SHOWWINDOW);

		::GetClientRect(hWnd, &currentRect);
		WINDOWHANDLEMANAGER->SetRect(currentRect);
		SyncInputViewport(hWnd);
		MouseCapture::RefreshClip(hWnd);

		if (!GraphicsContextManager::Instance()->ResizeSwapChain(clientW, clientH))
			return false;
		if (!bridge->ResizeSharedTexture(static_cast<uint32_t>(clientW), static_cast<uint32_t>(clientH)))
			return false;
		renderer->ResizeRenderTarget(static_cast<uint32_t>(clientW), static_cast<uint32_t>(clientH));
		if (renderer->GetRenderTargetWidth() != static_cast<uint32_t>(clientW)
			|| renderer->GetRenderTargetHeight() != static_cast<uint32_t>(clientH))
			return false;

		s_current = { mode, clientW, clientH };
		return true;
	}
}

int APIENTRY wWinMain(_In_ HINSTANCE hInstance,
	_In_opt_ HINSTANCE hPrevInstance,
	_In_ LPWSTR    lpCmdLine,
	_In_ int       nCmdShow)
{
	UNREFERENCED_PARAMETER(hPrevInstance);
	UNREFERENCED_PARAMETER(lpCmdLine);


#ifdef _UNICODE
	for (int i = 0; i < __argc; i++) {
		if (__wargv[i] && wcsstr(__wargv[i], L"-console") != nullptr) {
			ShowConsole = true;
			break;
		}
	}
#else
	for (int i = 0; i < __argc; i++) {
		if (__argv[i] && strstr(__argv[i], "-console") != nullptr) {
			ShowConsole = true;
			break;
		}
	}
#endif

	// 初始化全局字符串
	LoadStringW(hInstance, IDS_APP_TITLE, szTitle, MAX_LOADSTRING);
	LoadStringW(hInstance, IDC_WINDOWSPROJECT1, szWindowClass, MAX_LOADSTRING);
	MyRegisterClass(hInstance);

	// 执行应用程序初始化:
	if (!InitInstance(hInstance, nCmdShow))
	{
		return FALSE;
	}

	HACCEL hAccelTable = LoadAccelerators(hInstance, MAKEINTRESOURCE(IDC_WINDOWSPROJECT1));

	MSG msg;
	// 主消息循环:
	while (GetMessage(&msg, nullptr, 0, 0))
	{
		if (!TranslateAccelerator(msg.hwnd, hAccelTable, &msg))
		{
			TranslateMessage(&msg);
			DispatchMessage(&msg);
		}
	}

	return (int)msg.wParam;
}



//
//  函数: MyRegisterClass()
//
//  目标: 注册窗口类。
//
ATOM MyRegisterClass(HINSTANCE hInstance)
{
	WNDCLASSEXW wcex;

	wcex.cbSize = sizeof(WNDCLASSEX);

	wcex.style = CS_HREDRAW | CS_VREDRAW;
	wcex.lpfnWndProc = WndProc;
	wcex.cbClsExtra = 0;
	wcex.cbWndExtra = 0;
	wcex.hInstance = hInstance;
	wcex.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_Game));
	wcex.hCursor = LoadCursor(hInstance, MAKEINTRESOURCE(MYCURSOR));
	wcex.hbrBackground = (HBRUSH)GetStockObject(NULL_BRUSH);
	wcex.lpszMenuName = NULL;
	wcex.lpszClassName = szWindowClass;
	wcex.hIconSm = LoadIcon(wcex.hInstance, MAKEINTRESOURCE(IDI_Game));

	return RegisterClassExW(&wcex);
}

//
//   函数: InitInstance(HINSTANCE, int)
//
//   目标: 保存实例句柄并创建主窗口
//
//   注释:
//
//        在此函数中，我们在全局变量中保存实例句柄并
//        创建和显示主程序窗口。
//
BOOL InitInstance(HINSTANCE hInstance, int nCmdShow)
{
	WINDOWHANDLEMANAGER->SetHinstance(hInstance);
	const DisplaySettings::Config cfg = DisplaySettings::LoadFromFile();
	DisplaySettings::SetCurrent(cfg);

	int x = 0, y = 0, outerW = 0, outerH = 0, clientW = 0, clientH = 0;
	DisplaySettings::ComputeWindowRect(nullptr, cfg.mode, cfg.width, cfg.height,
		x, y, outerW, outerH, clientW, clientH);

	HWND hWnd = CreateWindowExW(DisplaySettings::ExStyleForMode(cfg.mode),
		szWindowClass, szTitle, DisplaySettings::StyleForMode(cfg.mode),
		x, y, outerW, outerH, nullptr, nullptr, hInstance, nullptr);
	if (!hWnd)
	{
		return FALSE;
	}

	ShowWindow(hWnd, nCmdShow);
	UpdateWindow(hWnd);

	return TRUE;
}

enum { sceneTick };	//定时器ID

namespace
{
	// 一个 UTF-16 码元转 UTF-8。WM_CHAR 送来的合成字符都在 BMP 以内；
	// 代理对（emoji 之类）会被拆成两次 WM_CHAR，这里不拼，先按两段分别推送。
	std::string Utf8FromCodeUnit(unsigned int code)
	{
		std::string out;
		if (code < 0x80)
		{
			out.push_back(static_cast<char>(code));
		}
		else if (code < 0x800)
		{
			out.push_back(static_cast<char>(0xC0 | (code >> 6)));
			out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
		}
		else
		{
			out.push_back(static_cast<char>(0xE0 | (code >> 12)));
			out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
		}
		return out;
	}

	void SyncInputViewport(HWND hWnd)
	{
		auto input = GameEngine::Instance().Input();
		if (!input)
			return;

		RECT rect{};
		if (!GetClientRect(hWnd, &rect))
			return;

		input->SetViewportRect(0.0f, 0.0f,
			static_cast<float>(rect.right - rect.left),
			static_cast<float>(rect.bottom - rect.top));
	}
}

namespace MousePosRecord
{
	int MoveX, MoveY, ClickX, ClickY;
}

namespace MouseCapture
{
	bool enabled = false;   // game wants the cursor locked (in-game, not menu)
	bool applied = false;   // cursor is currently hidden + clipped

	void ApplyClip(HWND hWnd)
	{
		if (!hWnd)
			return;
		RECT rect{};
		if (!GetClientRect(hWnd, &rect))
			return;
		POINT topLeft{ 0, 0 };
		POINT bottomRight{ rect.right, rect.bottom };
		ClientToScreen(hWnd, &topLeft);
		ClientToScreen(hWnd, &bottomRight);
		RECT clip{ topLeft.x, topLeft.y, bottomRight.x, bottomRight.y };
		ClipCursor(&clip);
	}

	void CenterCursor(HWND hWnd)
	{
		if (!hWnd)
			return;
		RECT rect{};
		if (!GetClientRect(hWnd, &rect))
			return;
		const int centerX = (rect.right - rect.left) / 2;
		const int centerY = (rect.bottom - rect.top) / 2;
		POINT point{ centerX, centerY };
		ClientToScreen(hWnd, &point);
		SetCursorPos(point.x, point.y);
		MousePosRecord::MoveX = centerX;
		MousePosRecord::MoveY = centerY;
	}

	// Applies or releases the cursor lock based on "enabled && focused".
	void Update(HWND hWnd, bool focused)
	{
		const bool want = enabled && focused && hWnd != nullptr;
		if (want == applied)
			return;

		applied = want;
		if (want)
		{
			while (ShowCursor(FALSE) >= 0) {}
			ApplyClip(hWnd);
			CenterCursor(hWnd);
		}
		else
		{
			ClipCursor(nullptr);
			while (ShowCursor(TRUE) < 0) {}
		}
	}

	void SetEnabled(HWND hWnd, bool value, bool focused)
	{
		enabled = value;
		Update(hWnd, focused);
	}

	bool IsEnabled() { return enabled; }
	bool IsApplied() { return applied; }

	void RefreshClip(HWND hWnd)
	{
		if (applied)
			ApplyClip(hWnd);
	}

	void Shutdown()
	{
		enabled = false;
		applied = false;
		ClipCursor(nullptr);
		while (ShowCursor(TRUE) < 0) {}
	}
}

// 宿主侧的输入裁决状态：模块请求由宿主每 tick Take 出来自行记录，
// 事件循环里按这份状态 + 窗口聚焦决定是否转发键鼠、是否锁定光标。
namespace GameHostInput
{
	bool cursorCaptured = false;
	bool mouseInputEnabled = true;
	bool keyboardInputEnabled = true;

	void TakeHostInputRequests()
	{
		auto& runtime = GameEngine::Instance().Runtime();
		const bool wasKeyboardEnabled = keyboardInputEnabled;
		const bool wasMouseEnabled = mouseInputEnabled;
		HostInputRequest requests[16];
		for (int round = 0; round < 4; ++round)
		{
			const size_t count = runtime.TakeHostInputRequests(requests, 16);
			if (count == 0)
				break;
			for (size_t i = 0; i < count; ++i)
			{
				switch (requests[i].kind)
				{
				case HostInputRequestKind::CursorCaptured:
					cursorCaptured = requests[i].value;
					break;
				case HostInputRequestKind::MouseInputEnabled:
					mouseInputEnabled = requests[i].value;
					break;
				case HostInputRequestKind::KeyboardInputEnabled:
					keyboardInputEnabled = requests[i].value;
					break;
				}
			}
		}

		if ((wasKeyboardEnabled && !keyboardInputEnabled) || (wasMouseEnabled && !mouseInputEnabled))
		{
			if (auto input = GameEngine::Instance().Input())
				input->ReleaseAllKeys();
		}
	}

	bool ShouldForwardKeyboardInput()
	{
		return keyboardInputEnabled && FocusManager::Instance()->ShouldProcessInput();
	}

	bool ShouldForwardMouseInput()
	{
		return mouseInputEnabled && FocusManager::Instance()->ShouldProcessInput();
	}
}

static void SyncMouseCapture(HWND hWnd)
{
	const bool captured = GameEngine::Instance().IsInitialized()
		&& GameHostInput::cursorCaptured;
	MouseCapture::SetEnabled(hWnd, captured, FocusManager::Instance()->ShouldProcessInput());
}

std::shared_ptr<std::thread> renderThread;
bool shouldStopRenderThread = false;

LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
	case WM_CREATE:
	{
		MousePosRecord::MoveX = -1;
		MousePosRecord::MoveY = -1;
		MousePosRecord::ClickX = 0;
		MousePosRecord::ClickY = 0;

		if (ShowConsole)
			CreateDebugConsole();

		RECT rect;
		GetClientRect(hWnd, &rect);
		WINDOWHANDLEMANAGER->SetHwnd(hWnd);
		WINDOWHANDLEMANAGER->SetRect(rect);


		std::string engineError;
		if (!GameEngine::Instance().Initialize(&engineError))
		{
			MessageBox(hWnd, Tool::UTF8ToWString(engineError).c_str(), L"引擎初始化失败", MB_OK);
			DestroyWindow(hWnd);
			break;
		}

		DisplaySettings::RegisterMessageHandler();

		std::string openProjectError;
		if (!GameEngine::Instance().Runtime().OpenProject("temp/project2/TestFPSDemo.project", &openProjectError))
		{
			MessageBox(hWnd, Tool::UTF8ToWString(openProjectError).c_str(), L"项目初始化失败", MB_OK);
			DestroyWindow(hWnd);
			break;
		}

		std::string renderError;
		if (!GameEngine::Instance().CreateRenderer(static_cast<uint32_t>(rect.right - rect.left), static_cast<uint32_t>(rect.bottom - rect.top), &renderError))
		{
			MessageBox(hWnd, Tool::UTF8ToWString(renderError).c_str(), L"渲染初始化失败", MB_OK);
			DestroyWindow(hWnd);
			break;
		}
		GameEngine::Instance().SetTargetFps(0);

		SyncInputViewport(hWnd);

		// 共用图形上下文（D3D11 设备/交换链 + D2D/DWrite/WIC）必须在启动渲染线程之前、
		// 界面线程里建好：渲染线程的出图桥和界面线程的加载框都用这一份。
		if (!GraphicsContextManager::Instance()->InitSharedGraphicsContext())
		{
			MessageBox(hWnd, _T("共用图形上下文创建失败"), L"Error", MB_OK);
			DestroyWindow(hWnd);
			return -1;
		}

		renderThread = std::make_shared<std::thread>(&RenderLoop, &shouldStopRenderThread);

		SetTimer(hWnd, sceneTick, 6, NULL);

		BusyLoaderDialog dialog;
		if (dialog.Create(WINDOWHANDLEMANAGER->GetHwnd(), WINDOWHANDLEMANAGER->GetHinstance()))
		{
			auto task = CoroTask::Run([]()->bool {
				WaitForInitScene3D();
				auto projectManager = GameEngine::Instance().Runtime().GetProjectManager();
				auto guid = projectManager->GetDefaultSceneGUID();
				if (guid.empty() || !GameEngine::Instance().Runtime().OpenScene(guid))
					GameEngine::Instance().Runtime().OpenEmptyScene(nullptr);
				return true;
				});

			dialog.Show(std::move(task), nullptr, "初始化游戏......");

			auto result = dialog.WaitResultAndClose();
			if (result == DialogResult::SUCCESSED)
			{
				GameEngine::Instance().StartSceneThread(1000.f / 165.f, 1000.f / 60.f);
				SyncMouseCapture(hWnd);
				InvalidateRect(hWnd, NULL, TRUE);
			}
			else if (result == DialogResult::FAILED)
			{
				MessageBox(WINDOWHANDLEMANAGER->GetHwnd(), L"游戏初始化失败！", TEXT("开始游戏"), MB_OK);
			}
		}

		break;
	}

	case WM_TIMER:
	{
		switch (wParam)
		{
		case sceneTick:
			if (auto input = GameEngine::Instance().Input())
				input->NewFrame();

			auto& engineRuntime = GameEngine::Instance().Runtime();

			if (engineRuntime.TakeQuitRequest())
			{
				DestroyWindow(hWnd);
				return 0;
			}

			// 设置面板提交的显示模式/分辨率请求在 UI 线程执行窗口与呈现资源重建
			DisplaySettings::Config pendingDisplay;
			if (DisplaySettings::Take(pendingDisplay))
				DisplaySettings::Apply(hWnd, pendingDisplay.mode, pendingDisplay.width, pendingDisplay.height);

			if (engineRuntime.HasPendingSceneChange())
			{
				std::string error;
				if (!GameEngine::Instance().Runtime().PumpSceneChanges(&error) && error.empty())
				{
				}
			}

			// 宿主每 tick 取走模块的光标/键鼠输入请求，并按裁决状态同步光标
			GameHostInput::TakeHostInputRequests();
			SyncMouseCapture(hWnd);

			break;
		}
		InvalidateRect(hWnd, NULL, TRUE);
		break;
	}

	case WM_ERASEBKGND:
	{
		return true;
		break;
	}

	case WM_KEYDOWN:
	case WM_KEYUP:
	{
		if (!GameHostInput::ShouldForwardKeyboardInput())
			break;
		const bool isKeyDown = (message == WM_KEYDOWN);
		const unsigned int scanCode = static_cast<unsigned int>((lParam >> 16) & 0xFF);
		const bool extended = (lParam & (1LL << 24)) != 0;
		if (auto input = GameEngine::Instance().Input())
			input->SetKeyDown(EngineKeyFromWin32MessageKey(int(wParam), scanCode, extended), isKeyDown);
		break;
	}

	case WM_CHAR:
	{
		if (!GameHostInput::ShouldForwardKeyboardInput())
			break;
		if (auto input = GameEngine::Instance().Input())
		{
			const unsigned int code = static_cast<unsigned int>(wParam);
			if (code >= 0x20 && code != 0x7F)
				input->PushTextInput(Utf8FromCodeUnit(code));
		}
		break;
	}

	case WM_SIZE:
	{
		SyncInputViewport(hWnd);
		MouseCapture::RefreshClip(hWnd);
		break;
	}

	case WM_MOUSEWHEEL:
	{
		if (!GameHostInput::ShouldForwardMouseInput())
			break;
		if (auto input = GameEngine::Instance().Input())
			input->PushMouseWheel(static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / static_cast<float>(WHEEL_DELTA));
		break;
	}

	case WM_KILLFOCUS:
	{
		FocusManager::Instance()->SetFocus(false);
		MouseCapture::Update(hWnd, false);
		if (auto input = GameEngine::Instance().Input())
		{
			input->SetActive(false);
			input->ReleaseAllKeys();
		}
		break;
	}

	case WM_SETFOCUS:
	{
		FocusManager::Instance()->SetFocus(true);
		if (auto input = GameEngine::Instance().Input())
		{
			input->SetActive(true);
			input->ReleaseAllKeys();
		}
		SyncMouseCapture(hWnd);
		break;
	}

	case WM_ACTIVATE:
	{
		// LOWORD(wParam) :
		// WA_ACTIVE - 通过非鼠标方式激活
		// WA_CLICKACTIVE - 通过鼠标点击激活  
		// WA_INACTIVE - 被停用
		bool active = (LOWORD(wParam) != WA_INACTIVE);
		break;
	}

	case WM_ACTIVATEAPP:
	{
		bool active = wParam != 0;
		FocusManager::Instance()->SetActive(active);
		SyncMouseCapture(hWnd);
		break;
	}

	case WM_COMMAND:
	{
		int wmId = LOWORD(wParam);
		int wmEvent = HIWORD(wParam);
		return DefWindowProc(hWnd, message, wParam, lParam);
	}

	case WM_MOUSEMOVE:
	{
		const int mouseX = LOWORD(lParam);
		const int mouseY = HIWORD(lParam);
		const bool forwardMouse = GameHostInput::ShouldForwardMouseInput();
		if (forwardMouse)
		{
			if (auto input = GameEngine::Instance().Input())
				input->SetMousePosition(static_cast<float>(mouseX), static_cast<float>(mouseY));
		}

		if (FocusManager::Instance()->ShouldProcessInput())
		{
			if (MouseCapture::IsApplied())
			{
				// Captured: report the offset from the window center and snap the cursor back.
				// SetMouseDelta accumulates within the current frame, so several moves per frame are fine.
				RECT rect{};
				GetClientRect(hWnd, &rect);
				const int centerX = (rect.right - rect.left) / 2;
				const int centerY = (rect.bottom - rect.top) / 2;
				const int deltaX = mouseX - centerX;
				const int deltaY = mouseY - centerY;
				if (deltaX != 0 || deltaY != 0)
				{
					if (forwardMouse)
					{
						if (auto input = GameEngine::Instance().Input())
							input->SetMouseDelta(float(deltaX), float(deltaY));
					}
					POINT center{ centerX, centerY };
					ClientToScreen(hWnd, &center);
					SetCursorPos(center.x, center.y);
					MousePosRecord::MoveX = centerX;
					MousePosRecord::MoveY = centerY;
				}
			}
			else
			{
				MousePosRecord::MoveX = mouseX;
				MousePosRecord::MoveY = mouseY;
			}

			InvalidateRect(hWnd, NULL, TRUE);
		}
		break;
	}

	case WM_LBUTTONDOWN:
	{
		if (GameHostInput::ShouldForwardMouseInput())
		{
			if (auto input = GameEngine::Instance().Input())
				input->SetKeyDown(EngineKey::MouseLeft, true);
		}

		if (!FocusManager::Instance()->ShouldProcessInput())
			break;

		MousePosRecord::ClickX = LOWORD(lParam);
		MousePosRecord::ClickY = HIWORD(lParam);

		InvalidateRect(hWnd, NULL, TRUE);
		break;
	}

	case WM_LBUTTONUP:
	{
		if (GameHostInput::ShouldForwardMouseInput())
		{
			if (auto input = GameEngine::Instance().Input())
				input->SetKeyDown(EngineKey::MouseLeft, false);
		}
		break;
	}

	case WM_RBUTTONDOWN:
	{
		if (GameHostInput::ShouldForwardMouseInput())
		{
			if (auto input = GameEngine::Instance().Input())
				input->SetKeyDown(EngineKey::MouseRight, true);
		}

		if (!FocusManager::Instance()->ShouldProcessInput())
			break;

		MousePosRecord::ClickX = LOWORD(lParam);
		MousePosRecord::ClickY = HIWORD(lParam);

		InvalidateRect(hWnd, NULL, TRUE);
		break;
	}

	case WM_RBUTTONUP:
	{
		if (GameHostInput::ShouldForwardMouseInput())
		{
			if (auto input = GameEngine::Instance().Input())
				input->SetKeyDown(EngineKey::MouseRight, false);
		}
		break;
	}

	case WM_MBUTTONDOWN:
	{
		if (GameHostInput::ShouldForwardMouseInput())
		{
			if (auto input = GameEngine::Instance().Input())
				input->SetKeyDown(EngineKey::MouseMiddle, true);
		}
		break;
	}

	case WM_MBUTTONUP:
	{
		if (GameHostInput::ShouldForwardMouseInput())
		{
			if (auto input = GameEngine::Instance().Input())
				input->SetKeyDown(EngineKey::MouseMiddle, false);
		}
		break;
	}

	case WM_DESTROY:
	{
		MouseCapture::Shutdown();
		shouldStopRenderThread = true;
		renderThread->join();
		// 呈现桥里的共享纹理是用引擎设备建的：设备销毁前（GameEngine::Shutdown）先放掉
		RenderManager::Instance()->getVulkanBridge()->Shutdown();
		GameEngine::Instance().StopSceneThread();
		GameEngine::Instance().CloseScene();
		GameEngine::Instance().Shutdown();
		PostQuitMessage(0);
		break;
	}
	default:
		return DefWindowProc(hWnd, message, wParam, lParam);
	}
	return 0;
}
