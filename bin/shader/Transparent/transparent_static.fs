#version 460 core

#include "shader/dataDef/MaterialTextureDef.comp"
#include "shader/dataDef/camerauboDef.comp"
#include "shader/Helper/lightingHelper.comp"

layout (location = 0) in vec3 FragPos;
layout (location = 1) in vec3 FragNormal;
layout (location = 2) in vec2 FragTextureCoords;
layout (location = 3) in mat3 TBN;
layout (location = 7) flat in uint materialIndex;

layout (set = 0, binding = 8) uniform sampler2D atlasShadowMap;

layout (location = 0) out vec4 FragColor;

void main()
{
	MaterialData material = materials[materialIndex];

	vec3 normal = calculateNormal(material, FragNormal, TBN, FragTextureCoords);
	// 双面材质支持：背面被光栅化时，几何法线和贴图法线仍然指向"模型正面"方向，
	// 需要翻转才能让光照计算（dot(N,L)/dot(N,V) 等）用到真正朝向摄像机的那一侧法线，
	// 否则背面会出现发黑/高光错误等问题（单面材质背面本来就被硬件剔除，不会走到这里，不受影响）
	vec3 geometryNormal = FragNormal;
	if (!gl_FrontFacing)
	{
		normal = -normal;
		geometryNormal = -geometryNormal;
	}
	if (dot(normal, normal) < 1e-6)
		discard;

	float opacity = calculateOpacity(material, FragTextureCoords);
	if (opacity < 0.005)
		discard;

	PBRProperties prop;
	getPBRProperties(material, FragTextureCoords, prop.albedo, prop.metallic, prop.roughness, prop.ambientOcclusion);

	// FragNormal 是插值的几何法线，阴影法线偏移用它
	vec3 lightingColor = CalcLightingWithGeometryNormal(camera.view, camera.position, camera.farPlane, atlasShadowMap, FragPos, normal, geometryNormal, prop);

	vec3 scatteringColor = prop.albedo;
	const float lightingFact = 0.9;
	const float scatteringFact = 0.1;

	FragColor = vec4(lightingColor * lightingFact + scatteringColor * scatteringFact, opacity);
}
