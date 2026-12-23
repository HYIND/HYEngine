#pragma once

#include "EngineExport.h"
#include <stdint.h>
#include <iostream>
#include <glm/glm.hpp>
#include <filesystem>

namespace fs = std::filesystem;

namespace Tool
{
	HY_ENGINE_API std::string ToLower(const std::string& str);
	HY_ENGINE_API std::string ToUpper(const std::string& str);

	HY_ENGINE_API std::string AnsiToUTF8(const std::string& ansiStr);
	HY_ENGINE_API std::string WStringToUTF8(const std::wstring& wstr);
	HY_ENGINE_API std::wstring UTF8ToWString(const std::string& str);

	HY_ENGINE_API int64_t GetTimestampMircoseconds();
	HY_ENGINE_API int64_t GetTimestampMilliseconds();
	HY_ENGINE_API int64_t GetTimestampSecond();

	HY_ENGINE_API std::string GetFormatSecondStr(int64_t timestamp_seconds);

	HY_ENGINE_API std::string GenerateSimpleUuid();

	HY_ENGINE_API float RadianToAngle(float radian);
	HY_ENGINE_API float AngleToRadian(float angle);

	HY_ENGINE_API glm::quat SafeQuatLookAt(const glm::vec3& direction);

	HY_ENGINE_API glm::quat RandomSpread(const glm::quat& baseQuat, float spreadAngle);

	HY_ENGINE_API glm::vec3 RandomLinear(const glm::vec3& minVal, const glm::vec3& maxVal);
	HY_ENGINE_API float RandomLinear(float minVal, float maxVal);

	HY_ENGINE_API float LinearLerp(float value1, float value2, float t);
	HY_ENGINE_API glm::vec3 LinearLerp(const glm::vec3& value1, const glm::vec3& value2, float t);

	HY_ENGINE_API glm::quat GetQuatFromRotate(float angle, const glm::vec3& axis);
	HY_ENGINE_API glm::vec3 GetDirectionFromRotate(const glm::quat& q);

	// 将色温（开尔文）转换为线性 RGB 值
	// 输入: temperature (K), 有效范围 1000K ~ 40000K
	// 输出: R, G, B (线性空间, 范围 0.0 ~ 1.0)
	HY_ENGINE_API glm::vec3 ColorTemperatureToRGB(float temperature);

	// 父子路径判断，
	// 如果child或者parent是相对目录，基于base拼接成完整的绝对路径
	HY_ENGINE_API bool IsSubDirectory(const fs::path& child, const fs::path& parent, const fs::path& base = fs::current_path());

	// 直接父子判断
	HY_ENGINE_API bool IsImmediateSubDirectory(const fs::path& child, const fs::path& parent, const fs::path& base = fs::current_path());
}

