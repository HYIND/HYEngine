#pragma once

#ifdef _DEBUG
#pragma comment(lib, "HYEngineCore_d.lib")
#pragma comment(lib, "net_d.lib")
#pragma comment(lib, "public_d.lib")

#else
#pragma comment(lib, "HYEngineCore.lib")
#pragma comment(lib, "net.lib")
#pragma comment(lib, "public.lib")

#endif
