#pragma once


#include <iostream>
#include <string.h>
#include <chrono>
#include <random>
#include <sstream>
#include <string>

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
