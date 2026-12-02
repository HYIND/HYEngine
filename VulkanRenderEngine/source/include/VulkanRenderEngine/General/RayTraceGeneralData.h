#pragma once

#include "glm\glm.hpp"
#include "VulkanRenderEngine/Base/DynamicBlock.h"
#include "VulkanRenderEngine/Base/Light.h"
#include "VulkanRenderEngine/Base/AtlasMap.h"
#include "VulkanRenderEngine/General/RenderItem.h"
#include "VulkanRenderEngine/General/RenderState.h"
#include "VulkanRenderEngine/General/SegmentBufferManager.h"
#include "VulkanRenderEngine/General/SegmentBufferBase.h"
#include <cstddef>

#include "VulkanRenderEngine/General/RenderHelper.h"
#include "VulkanRenderEngine/General/BVHBuilder.h"
#include "VulkanRenderEngine/GlobalConfig.h"

struct alignas(16) comp_Vertex {
	alignas(16) glm::vec3 position;
};

struct alignas(16) comp_Triangle {
	comp_Vertex v0;
	comp_Vertex v1;
	comp_Vertex v2;
};

struct alignas(16) comp_Vertex_Extension {
	alignas(16) glm::vec3 normal;
	alignas(16) glm::vec2 texCoords;

	alignas(16) glm::vec3 Tangent;
	alignas(16) glm::vec3 Bitangent;
};
static_assert(sizeof(comp_Vertex_Extension) == 64, "Triangle_Extension vertex stride must match RayTraceGeneral.comp");

struct alignas(16) comp_Triangle_Extension {
	comp_Vertex_Extension v0;
	comp_Vertex_Extension v1;
	comp_Vertex_Extension v2;
};
static_assert(sizeof(comp_Triangle_Extension) == 192, "Triangle_Extension stride must match RayTraceGeneral.comp");

struct alignas(16) comp_MeshData
{
	alignas(16) glm::mat4 model;
	alignas(16) glm::mat4 invModel;

	glm::vec4 normalMatRow1;
	glm::vec4 normalMatRow2;
	glm::vec4 normalMatRow3;

	int triangleFirst;  //triangles中的首个Triangle位置
	int triangleCount;  //Triangle数量

	int bvhNodeFirst;   //meshBVHNodeBuffer.nodes中的首个bvhnode位置
	int bvhNodeCount;   //bvhnode数量
	alignas(16) glm::mat4 prevModel;

	uint32_t entityId = UINT32_MAX;	// 所属实体，追加在末尾不挪动旧字段偏移；见 RenderItem::Item::entityId
};
static_assert(sizeof(comp_MeshData) == 272, "MeshData layout must match RayTraceGeneral.comp (both RayTrace/ and RTCoreRayTrace/ variants don't share this struct, only RayTrace/RayTraceGeneral.comp does)");

struct alignas(16) comp_MeshMatData
{
	comp_MeshData mesh;
	MaterialData material;
};
