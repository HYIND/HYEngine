#pragma once

#include "Project/AssetMeta.h"

class ProjectManager;

namespace EffectEditor
{
	void Open(const AssetGUID& guid);
	void Draw(ProjectManager* projectManager);
}
