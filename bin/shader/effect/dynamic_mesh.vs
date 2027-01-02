#version 460 core

#include "shader/dataDef/camerauboDef.comp"
#include "shader/effect/particle_common.comp"

layout(std430, set = 0, binding = 0) readonly buffer EffectInstances { ParticleInstance instances[]; };
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aUV;
layout(location = 2) in vec4 aColor;

layout(location = 0) out vec2 FragUV;
layout(location = 1) out vec3 FragWorldPos;
layout(location = 2) out vec4 FragColor;
layout(location = 3) flat out uint FragMask;
layout(location = 4) flat out uint FragMaterialIndex;
layout(location = 5) flat out uint FragFlags;
layout(location = 6) flat out vec4 EffectUV;
layout(location = 7) flat out vec4 EffectAtlas;
layout(location = 8) flat out vec4 EffectNoise;

void main()
{
	ParticleInstance inst = instances[gl_InstanceIndex];
	FragWorldPos = inst.position + RotateByQuat(inst.rotation, aPosition * inst.scale);
	FragUV = aUV;
	FragColor = aColor * inst.color;
	FragMask = inst.mask;
	FragMaterialIndex = inst.materialIndex;
	FragFlags = inst.flags;
	EffectUV = inst.effectUV;
	EffectAtlas = inst.effectAtlas;
	EffectNoise = inst.effectNoise;
	gl_Position = camera.projView * vec4(FragWorldPos, 1.0);
}
