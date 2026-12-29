#version 460 core

#include "shader/dataDef/camerauboDef.comp"

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aTexCoords;
layout (location = 3) in vec3 aTangent;
layout (location = 4) in vec3 aBitangent;

layout(set = 0, binding = 2) buffer Transforms{
    mat4 models[];
};

void main()
{
    vec4 worldPos = models[gl_BaseInstance] * vec4(aPos, 1.0); 
    // HZB 深度金字塔用未抖动投影，避免视锥边界与层级最小深度每帧微移
    gl_Position = camera.nonJitteredProjection * camera.view * worldPos;
}