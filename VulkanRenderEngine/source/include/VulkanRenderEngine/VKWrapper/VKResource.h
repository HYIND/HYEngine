#pragma once

#include "EngineExport.h"
#include "vkstdafx.h"
#include "VulkanRenderEngine/VKCore/CoreGeneral.h"
#include "VKCommandBuffer.h"

namespace VKWrapper {
	class HY_ENGINE_API IVKResource
	{
	public:
		virtual ~IVKResource() = default;
		virtual void Destroy() = 0;
	};
} // namespace VKWrapper