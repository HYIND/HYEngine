#pragma once

#include "ImguiLayout.h"

extern bool WantToAddDirLight;
extern bool WantToAddPointLight;
extern bool WantToAddSpotLight;
extern bool WantToAddAreaLight;
extern bool WantToAddCube;
extern bool WantToAddSphere;
extern bool WantToAddEmptyEntity;
extern bool WantToAddDDGIVolume;
extern bool g_showSelectionBounds;
extern VkDevice g_Device;

const char* GetOpName(ImGuizmo::OPERATION operation);
const char* GetModeName(ImGuizmo::MODE mode);
