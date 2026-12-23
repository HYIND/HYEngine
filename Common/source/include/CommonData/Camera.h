#pragma once

#include "EngineExport.h"
#include <glm/glm.hpp>

struct HY_ENGINE_API CameraFrontData {
	glm::vec3 cameraFront;
	glm::vec3 cameraRight;
	glm::vec3 cameraUp;

	CameraFrontData(float yaw, float pitch, const glm::vec3& worldUp);
	CameraFrontData(const glm::vec3& front, const glm::vec3& worldUp);

private:
	void updateCameraVectors(float yaw, float pitch, const glm::vec3 worldUp);
};

class HY_ENGINE_API CameraHelper
{

public:
	static glm::mat4 GetPerspectiveProjectionMatrix(float aspect, float fov, float nearPlane, float farPlane);
	static glm::mat4 GetPerspectiveProjectionMatrix(uint32_t width, uint32_t height, float fov, float nearPlane, float farPlane);
	static glm::mat4 GetViewMatrix(const glm::vec3& position, const glm::vec3 cameraFront, const glm::vec3 worldUp);

	// 第一人称叠加层（UE Morph 方案）：
	// 在相机相对空间（与 glm::lookAt 一致，前方 -Z）里做 S = diag(scale*r, scale*r, scale)，
	//   r = tan(worldFov/2) / tan(firstPersonFov/2)  → 独立 FOV（窄 FOV 时 r>1，物体在屏幕上变大）
	//   scale ∈ (0,1]                                 → 深度压缩，把几何整体拉向相机（防穿模；越小越靠前）
	// 返回世界空间矩阵 M = inverse(view) * S * view，可直接右乘到模型矩阵；投影矩阵本身不变。
	// 参数非法或等价于不变形时返回单位阵。
	static glm::mat4 GetFirstPersonTransform(const glm::mat4& view, float worldFovDeg, float firstPersonFovDeg, float firstPersonScale);

	// 规整第一人称参数：firstPersonFov <= 0 / 越界 → 回退为 worldFov；firstPersonScale 夹到 (0, 1]。
	static void SanitizeFirstPerson(float worldFovDeg, float& firstPersonFovDeg, float& firstPersonScale);

	// NaN 防护：把相机基向量整理成单位正交的 front/up/right。
	// front 为零/非有限 → (0,0,-1)；up 为零/非有限 → (0,1,0)；front 与 up 平行 → 换一根参考轴。
	// 正常输入结果与原算法一致（right = normalize(cross(front, up))，up = cross(right, front)）。返回是否做了修正。
	static bool SanitizeBasis(glm::vec3& front, glm::vec3& up, glm::vec3& right);
	// aspect/fov/near/far 非法（非有限、<=0、far<=near、fov 超出 (0,179)）时换成安全值。返回是否做了修正。
	static bool SanitizeProjection(float& aspect, float& fov, float& nearPlane, float& farPlane);
	static bool IsFinite(const glm::vec3& v);

};