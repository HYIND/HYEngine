#version 460 core

#include "shader/dataDef/ShadowMaterialTextureDef.comp"
#include "shader/Helper/evsmHelper.comp"

// 面光源专用的阴影写入 shader。和 dir/spot 的深度 shader 的唯一区别:除了深度,
// 还要往颜色附件写 EVSM 的四个矩 —— 这就是"面光源单独一条 render pass"的原因
// (dir/spot/point 的管线不声明颜色附件,不能和它共用同一个 render pass)。

layout (location = 0) in vec2 FragTextureCoords;
layout (location = 1) flat in uint viewIndex;
layout (location = 2) flat in uint dataIndex;

struct TransMatIndex
{
	mat4 model;
	uint materialIndex;
};

layout(binding = 4) buffer ShadowMatrices
{
	mat4 shadowMatrices[];
};

layout(binding = 5) buffer Transforms
{
	TransMatIndex data[];
};

// 每盏灯的 EVSM 指数(CPU 端 kAreaShadowEvsmExponent),按视口索引取;vec4 只是为了 16 字节步长
layout(binding = 6) buffer AreaLightShadowProps
{
	vec4 props[];
};

layout(location = 0) out vec4 outEvsmMoments;

// ---------------- 自遮挡(斜率)偏移 ----------------
// 重要修正:硬件的 depthBias(setDepthBias)只作用于「深度附件」的深度测试与写入,
// 不会改变 gl_FragCoord.z。而 EVSM 的四个矩是用 gl_FragCoord.z 算出来的 ——
// 所以 CPU 侧 setDepthBias 传进来的 slope/constant bias 对矩【完全无效】,
// Inspector 上面光源那两项也只是改深度图、而采样端根本不读深度图。
// 之前靠"硬件 bias 会生效"留下的那条注释是错的,真正起作用的自遮挡保护只有几何法线偏移,
// 而它在掠射角下严重不足,这就是地面那排硬点的来源。所以这里自己算导数补上。
//
// 为什么在线性深度域算而不是直接在 gl_FragCoord.z 上算:
// z 是透视非线性的,斜率偏移量在不同距离上的物理含义完全不同,没法给一个稳定的上限;
// 换成线性距离(米)之后 dFdx/dFdy 就是「相邻像素的真实深度差」,量纲直观,上限也好定。
const float kAreaShadowSlopeScale = 2.0f;
// 上限(米)。远处细碎三角形或极端掠射时导数会暴涨,不夹住会把遮挡体整体推穿(脱影)
const float kAreaShadowSlopeMaxBias = 0.05f;

void main()
{
	mat4 lightSpaceMatrix = shadowMatrices[viewIndex];
	float nearPlane, farPlane;
	EvsmPerspectiveNearFar(lightSpaceMatrix, nearPlane, farPlane);

	// 深度仍走硬件插值深度(不写 gl_FragDepth),这样 early-Z 不会被关掉
	float viewDepth = EvsmDepthToViewDepth(gl_FragCoord.z, nearPlane, farPlane);

	// 导数必须在任何 discard 之前取:隐式导数按 2x2 quad 计算,
	// 如果同 quad 里有像素已经被 discard,这里读到的值不可靠
	float depthSlope = max(abs(dFdx(viewDepth)), abs(dFdy(viewDepth)));
	viewDepth += min(depthSlope * kAreaShadowSlopeScale, kAreaShadowSlopeMaxBias);

	// 透明物体(带 opacity 贴图)在阴影图里要按 alpha 裁掉,否则叶子/栅栏会投出一整块实心阴影
	ShadowMaterialData material = shadowMaterials[data[dataIndex].materialIndex];
	if (calculateOpacity(material, FragTextureCoords) < 0.02)
		discard;

	// 走公共函数,不要在这里重写一遍 (viewDepth-near)/(far-near):
	// 读取端用的是 EvsmNormalizedDepth,两边一旦有一处改动就容易只改一边,表现为阴影整体错位/漏光
	float normalizedDepth = EvsmNormalizedDepth(lightSpaceMatrix, viewDepth);

	outEvsmMoments = EvsmMoments(normalizedDepth, props[viewIndex].x);
}
