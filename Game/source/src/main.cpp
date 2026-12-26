
#include "stdafx.h"
#include "RenderProcess.h"
#include "Manager/GraphicsContextManager.h"

#include "GameEngine.h"
#include "Input/EngineKey.h"
#include "UI/UiTypes.h"

#include "GeneralManager/RenderManager.h"
#include "GeneralManager/FocusManager.h"
#include "GeneralManager/WindowHandleManager.h"

#include "BusyLoaderDialog.h"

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
	HWND hWnd = CreateWindowW(szWindowClass, szTitle, WS_VISIBLE | WS_OVERLAPPEDWINDOW ^ WS_THICKFRAME ^ WS_MAXIMIZEBOX | WS_CLIPCHILDREN | WS_EX_COMPOSITED | WS_EX_LAYERED,
		CW_USEDEFAULT, 0, 1600, 900, nullptr, nullptr, hInstance, nullptr);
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
