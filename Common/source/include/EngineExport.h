#pragma once

#ifdef HY_ENGINE_CORE_EXPORTS
#define HY_ENGINE_API __declspec(dllexport)
#else
#define HY_ENGINE_API __declspec(dllimport)
#endif