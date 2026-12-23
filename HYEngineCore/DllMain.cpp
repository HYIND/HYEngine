#include <Windows.h>

#ifdef _DEBUG
#pragma comment(lib, "Common_d.lib")
#pragma comment(lib, "PlatformRuntime_d.lib")
#pragma comment(lib, "AssetRuntime_d.lib")
#pragma comment(lib, "VulkanRenderEngine_d.lib")
#pragma comment(lib, "shaderc_combinedd.lib")
#pragma comment(lib, "assimp_d.lib")
#pragma comment(lib, "DirectXTex_d.lib")
#pragma comment(lib, "net_d.lib")
#pragma comment(lib, "public_d.lib")
#else
#pragma comment(lib, "Common.lib")
#pragma comment(lib, "PlatformRuntime.lib")
#pragma comment(lib, "AssetRuntime.lib")
#pragma comment(lib, "VulkanRenderEngine.lib")
#pragma comment(lib, "shaderc_combined.lib")
#pragma comment(lib, "assimp.lib")
#pragma comment(lib, "DirectXTex.lib")
#pragma comment(lib, "net.lib")
#pragma comment(lib, "public.lib")
#endif

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved)
{
    return TRUE;
}