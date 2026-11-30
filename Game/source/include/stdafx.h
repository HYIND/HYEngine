#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif


#ifdef _DEBUG
#pragma comment(lib, "PlatformRuntime_d.lib")
#pragma comment(lib, "VulkanRenderEngine_d.lib")
#pragma comment(lib, "Common_d.lib")
#pragma comment(lib, "net_d.lib")
#pragma comment(lib, "public_d.lib")
#pragma comment(lib, "assimp_d.lib")

#pragma comment(lib, "BulletCollision_Debug.lib")
#pragma comment(lib, "BulletDynamics_Debug.lib")
#pragma comment(lib, "BulletInverseDynamics_Debug.lib")
#pragma comment(lib, "BulletInverseDynamicsUtils_Debug.lib")
#pragma comment(lib, "BulletSoftBody_Debug.lib")
#pragma comment(lib, "LinearMath_Debug.lib")

#else
#pragma comment(lib, "PlatformRuntime.lib")
#pragma comment(lib, "AssetRuntime.lib")
#pragma comment(lib, "VulkanRenderEngine.lib")
#pragma comment(lib, "Common.lib")
#pragma comment(lib, "net.lib")
#pragma comment(lib, "public.lib")
#pragma comment(lib, "assimp.lib")

#pragma comment(lib, "BulletCollision.lib")
#pragma comment(lib, "BulletDynamics.lib")
#pragma comment(lib, "BulletInverseDynamics.lib")
#pragma comment(lib, "BulletInverseDynamicsUtils.lib")
#pragma comment(lib, "BulletSoftBody.lib")
#pragma comment(lib, "LinearMath.lib")
#endif


#include <iostream>
#include <string.h>
#include <chrono>
#include <random>
#include <sstream>
#include <string>

#include "Tank_War.h"
#include "framework.h"

#include <comdef.h>

#include <signal.h>
#include <regex>
#include <thread>

#include <vector>
#include <queue>
#include <mutex> 

#include <set>
#include <map>
#include <unordered_map>
#include <timeapi.h>
#pragma comment(lib,"Winmm.lib")

#include <type_traits>

#define LOGGERMODE_ON
#include "Helper/Log.h"

#include "Helper/Tools.h"

#define _USE_MATH_DEFINES
#include <math.h>

#include "nlohmann/json.hpp"

using json = nlohmann::json;
