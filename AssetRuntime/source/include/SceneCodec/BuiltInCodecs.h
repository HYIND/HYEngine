#pragma once

#include "EngineExport.h"
#include "SceneCodec/ComponentCodec.h"

namespace NBuiltInCodecs
{
    HY_ENGINE_API std::vector<NComponentCodec::ComponentCodec> GenerateBuiltInCodecs();
}