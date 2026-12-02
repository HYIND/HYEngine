#version 460 core

// 粒子预览的 HDRI 背景：顶点着色器复用 material_preview_sky.vs（纯位置透传，和用途无关，天然可共享）。
// 片元着色器是新写的线性版本：和 material_preview_sky.fs 的区别是不在这里做 ACES/gamma——
// 粒子预览的背景和粒子画进同一张线性 HDR 缓冲，之后统一交给 GlobalPostProcessPass 做一次色调映射，
// 如果背景自己先 tonemap 一遍、粒子又在最终步骤里 tonemap 一遍，背景会比粒子暗/色偏，两者不能共用这个文件。

layout (location = 0) in vec2 NdcPos;

layout (set = 0, binding = 0) uniform samplerCube backgroundCube;

// 和 EffectPass.cpp 里的 PreviewSkyPushConstants 布局一致
layout (push_constant) uniform SkyParams
{
	mat4 invViewProjRotation;	// (投影 × 只有旋转的视图矩阵) 的逆
	vec4 params;				// x：未使用，y：环境绕 Y 轴旋转（弧度），z：环境强度，w：背景 mip 级
} pc;

layout (location = 0) out vec4 FragColor;

vec3 ToEnvironment(vec3 dir)
{
	float s = sin(pc.params.y);
	float c = cos(pc.params.y);
	return vec3(c * dir.x - s * dir.z, dir.y, s * dir.x + c * dir.z);
}

void main()
{
	vec4 farPoint = pc.invViewProjRotation * vec4(NdcPos, 1.0, 1.0);
	vec3 dir = normalize(farPoint.xyz / farPoint.w);

	vec3 color = textureLod(backgroundCube, ToEnvironment(dir), pc.params.w).rgb * max(pc.params.z, 0.0);
	FragColor = vec4(color, 1.0);	// 线性 HDR，不做 tonemap/gamma
}
