#pragma once

#include "ECSCore/IComponent.h"
#include "CommonData/RenderOverlay.h"

struct Renderable : public IComponent
{
	bool visible = true;
	RenderOverlay overlayTarget = RenderOverlayDef::SceneView; //仅3D生效
};