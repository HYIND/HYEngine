#pragma once

#include <iostream>
#include "Config.h"

// config.ini 文件不存在时
// Config::Instance() 会抛 File_not_found，它本身没有文件缺失容错。
// 本头文件的全局常量在静态初始化期求值，异常一旦逃逸会直接 std::terminate，
// 所以这里兜底：文件缺失时视为空配置，回落到默认值（等价于服务发现不可用）。
namespace EndPointConfigDetail
{
template <class T>
T ReadOrDefault(const std::string& key, const T& defaultValue)
{
	try
	{
		return Config::Instance()->Read(key, defaultValue);
	}
	catch (const Config::File_not_found&)
	{
		std::cerr << "[EndPointConfig] config.ini not found, fallback to default for key '" << key << "'" << std::endl;
		return defaultValue;
	}
}
} // namespace EndPointConfigDetail

const std::string ServiceDiscoveryIP = EndPointConfigDetail::ReadOrDefault(std::string("ServiceDiscoveryIP"), std::string(""));
const int ServiceDiscoveryPort = EndPointConfigDetail::ReadOrDefault(std::string("ServiceDiscoveryPort"), 0);
