#pragma once

#include "EngineExport.h"
#include <string>
#include <tchar.h>
#include <map>

namespace FileIO
{

	HY_ENGINE_API bool SelectFolder(std::string& folderPath, const std::string& title = "请选择文件夹");
	HY_ENGINE_API bool OpenOneFile(std::string& filePath, const std::map<std::string, std::string>& filters = {});
	HY_ENGINE_API bool SaveOneFile(std::string& filePath, const std::string& defaultFileName = "", std::string defExt = "", const std::map<std::string, std::string>& filters = {}, const std::string& initialDirectory = "");

	HY_ENGINE_API bool LoadFile(const TCHAR* filename, char*& buf, int& len);
	HY_ENGINE_API bool SaveFile(const TCHAR* filename, const char* buf, int len);
}
