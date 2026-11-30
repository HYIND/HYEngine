#pragma once

#include "CommonData/AssetGUIDDef.h"

class ProjectManager;

namespace AudioAssetEditor
{
	void Open(const AssetGUID& guid);
	void Draw(ProjectManager* projectManager);
	void Stop();
}
