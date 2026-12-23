#include "EngineExport.h"
#include "glm/glm.hpp"

HY_ENGINE_API glm::mat4 vkPerspective(float radians, float aspect, float nearplane, float farplane);

HY_ENGINE_API glm::mat4 vkOrtho(float left, float right, float bottom, float top, float zNear, float zFar);
