#pragma once

#include "EngineExport.h"
#include "vkstdafx.h"
#include "VulkanRenderEngine/VKWrapper/VKCommandBuffer.h"

constexpr inline int __default_shadow_side = 1024;

class HY_ENGINE_API Light
{
public:
	Light();
	Light(const glm::vec3& color);

public:
	void SetColor(const glm::vec3& c);
	void SetColor(float r, float g, float b);
	void SetColorTemperature(float temp);

	void SetCastShadow(bool value);
	void SetShadowMapSize(uint32_t w);
	void SetShadowNormalBias(float texels);
	void SetShadowSlopeBias(float slope);

	void SetVolumeLightEnable(bool value);
	void SetVolumeLightEffectByAtmospher(bool value);
	void SetVolumetricScatteringIntensity(float value);

public:
	glm::vec3 GetColor() const;

	bool GetCastShadow() const;
	uint32_t GetShadowMapSize() const;
	float GetShadowNormalBias() const;
	float GetShadowSlopeBias() const;

	bool GetVolumeLightEnable() const;
	bool GetVolumeLightEffectByAtmospher() const;
	float GetVolumetricScatteringIntensity() const;

protected:
	glm::vec3 _color = glm::vec3(1.0f);
	uint32_t _shadowMapSize = __default_shadow_side;
	bool _castShadow = true;
	float _shadowNormalBias = 1.0f;	// 法线偏移（单位：阴影贴图 texel）
	float _shadowSlopeBias = 2.0f;	// 斜率深度偏移（光栅化 depthBias 的 slopeFactor）
	bool volumeLightEnable = false;
	bool _volumeLightEffectByAtmospher = false;
	float _volumetricScatteringIntensity = 1.0f;
};

class HY_ENGINE_API DirLight :public Light
{
public:
	DirLight(const glm::vec3& direction,
		const glm::vec3& color = glm::vec3(1.0f),
		float luxIntensity = 3);

	DirLight(const glm::vec3& direction,
		float colorTemperature,
		float luxIntensity = 3);

	~DirLight();

	void SetDirection(const glm::vec3& dir);
	void SetDirection(float x, float y, float z);
	void SetIntensity(float lux);
	void SetCascadeLevel(uint32_t level);
	void SetShadowDistance(float distance);
	void SetCascadeSplitLambda(float lambda);

	glm::vec3 GetDirection() const;
	float GetIntensity() const;
	glm::mat4 GetLightSpaceMatrix() const;
	glm::mat4 GetLightSpaceMatrixWithFrustumCorners(const glm::mat4& projection, const glm::mat4& view, glm::vec3* center = nullptr, float* radius = nullptr) const;
	uint32_t GetCascadeLevel() const;
	float GetShadowDistance() const;
	float GetCascadeSplitLambda() const;

	// 级联 index 的 shadow map 边长（atlas 里分配的那块）。公式只依赖级联数和 shadowMapSize，
	// 与相机、视锥、atlas 分配都无关，所以选 LOD（atlas 还没分配时）也能直接用。
	uint32_t GetCascadeTileSize(uint32_t index) const;

private:
	glm::vec3 _direction;
	float _luxIntensity = 1000.f;
	uint32_t _cascadeLevel;	//阴影级联
	float _shadowDistance = 200.0f;		// 阴影距离（米），和相机远平面无关
	float _cascadeSplitLambda = 0.75f;	// 级联切分比例：0 均匀 ~ 1 对数
};

struct CascadeSplit
{
	float nearPlane;
	float farPlane;
	glm::mat4 projection;
};

// 把 [near, far] 按 lambda 混合对数/均匀切成 cascadeCount 段。
// 选级和阴影绘制必须用同一份切分，所以放在这里共用，不要各处再写一遍。
HY_ENGINE_API std::vector<CascadeSplit> CalculateCascadeSplit(float fov, float aspect, float nearPlane, float farPlane, uint32_t cascadeCount, float lambda = 0.75f);

class HY_ENGINE_API PointLight :public Light
{
public:
	PointLight(const glm::vec3& position,
		const glm::vec3& color = glm::vec3(1.0f),
		float cdIntensity = 300.f
	);
	PointLight(const glm::vec3& position,
		float colorTemperature,
		float cdIntensity = 300.f
	);

	void Draw(std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd);

	~PointLight();

	void SetPosition(const glm::vec3& pos);
	void SetPosition(float x, float y, float z);
	void SetIntensity(float cd);
	// 光照范围半径(米)。<= 0 恢复为按光强自动解析,> 0 直接使用设定值
	void SetRadius(float radius);

	glm::vec3 GetPosition() const;
	float GetIntensity() const;
	float GetRadius() const;

private:
	glm::vec3 _position;
	float _cdIntensity;
	float _radius = 0.0f;
};

class HY_ENGINE_API SpotLight :public Light
{
public:
	SpotLight(const glm::vec3& position,
		const glm::vec3& direction,
		float cutOffAngle,
		float outercutOffAngle,
		const glm::vec3& color = glm::vec3(1.0f),
		float cdIntensity = 300.f
	);
	SpotLight(const glm::vec3& position,
		const glm::vec3& direction,
		float cutOffAngle,
		float outercutOffAngle,
		float colorTemperature,
		float cdIntensity = 300.f
	);

	void Draw(std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd);

	~SpotLight();

	void SetPosition(const glm::vec3& pos);
	void SetPosition(float x, float y, float z);
	void SetIntensity(float cd);
	// 光照范围半径(米)。<= 0 恢复为按光强自动解析,> 0 直接使用设定值
	void SetRadius(float radius);

	void SetDirection(const glm::vec3& dir);
	void SetDirection(float x, float y, float z);

	void SetCutOffAngle(float cut);
	void SetOuterCutOffAngle(float outerCut);

	glm::vec3 GetPosition() const;
	glm::vec3 GetColor() const;
	float GetIntensity() const;
	glm::vec3 GetDirection() const;
	float GetCutOffAngle() const;
	float GetOuterCutOffAngle() const;

	glm::mat4 GetLightSpaceMatrix() const;
	float GetRadius() const;

private:
	glm::vec3 _position;
	float _cdIntensity;
	float _radius = 0.0f;
	glm::vec3 _direction;
	float _cutOffAngle;
	float _outercutOffAngle;
};

class Texture2D;

class HY_ENGINE_API AreaLight :public Light
{
public:
	AreaLight(const glm::vec3& position,
		const glm::quat& rotation,
		float width = 1.0f,
		float height = 1.0f,
		const glm::vec3& color = glm::vec3(1.0f),
		float cdIntensity = 300.f,
		bool twoSided = false,
		const std::shared_ptr<Texture2D>& texture = nullptr
	);

	~AreaLight();

	void SetPosition(const glm::vec3& pos);
	void SetIntensity(float cd);
	void SetRotation(const glm::quat& rotation);
	void SetSize(float width, float height);
	void SetTwoSided(bool value);
	// 光照范围半径(米)。<= 0 恢复为按光强自动解析,> 0 直接使用设定值
	void SetRadius(float radius);

	glm::vec3 GetPosition() const;
	float GetIntensity() const;
	glm::quat GetRotation() const;
	glm::vec3 GetDirection() const;
	glm::vec3 GetRight() const;
	glm::vec3 GetUp() const;
	float GetWidth() const;
	float GetHeight() const;
	bool GetTwoSided() const;
	std::shared_ptr<Texture2D> GetTexture() const;

	// 物理衰减半径(阴影 far_plane 用),和 SpotLight::GetRadius 同一个公式,不是 width/height 那个几何尺寸
	float GetRadius() const;

	// 阴影锥角(全角,度)。只决定「阴影能覆盖多宽」,不决定光照范围(LTC 光照永远是法线半球/双面全向)。
	// 默认 150 度(±75 度)是 EVSM 前提下取的:再宽边缘 texel 拉伸会开始吃掉细节,再窄又会露出"照亮但无影"的带状区域。
	// 单张透视投影到不了 180 度,这是投影本身的定义域限制,不是参数没调好
	float GetShadowConeAngle() const;
	void SetShadowConeAngle(float degrees);

	// EVSM 矩指数(半影对比度)。越大半影越锐、浮空遮挡收敛越快,越小越柔但易漏光
	float GetShadowEvsmExponent() const;
	void SetShadowEvsmExponent(float exponent);

	// 半影柔和度倍率,乘在「按子图宽度算出的模糊半径」上。1.0 = 引擎默认换算
	float GetShadowPenumbraScale() const;
	void SetShadowPenumbraScale(float scale);

	// 近平面缩放,乘在「半对角线 × 0.02」的默认近平面上,用于救回被近平面裁掉的贴脸遮挡物
	float GetShadowNearPlaneScale() const;
	void SetShadowNearPlaneScale(float scale);

	// 阴影深度范围(米):从近平面往后画多远。这是 EVSM 的「分辨率开关」,不是光照衰减范围。
	//
	// 为什么必须单独给一个值、不能沿用 GetRadius()(光照衰减半径,300cd 的灯算出来 138m):
	// EVSM 的分辨力完全靠 exp(c·d) 放大深度差,d = (z-near)/(far-near)。far 一旦远大于实际遮挡距离,
	// 3m 处的遮挡体和它身后 0.5m 的接收点归一化后只差 0.0036,乘 c=5 之后 exp 只差 2%,
	// 切比雪夫上界算出来 ≈ 0.86 —— 也就是「遮挡体正后方还有 86% 的光」,这就是漏光。
	// far 紧到 15m 后同一个位置的上界降到 ≈ 0.06,漏光才回到正常量级。
	// 代价:超出这个距离的遮挡体不写进阴影图(表现为远处没有阴影),所以按场景调,别一味压小
	float GetShadowDistance() const;
	void SetShadowDistance(float meters);

	// 虚拟聚光灯视锥矩阵(阴影用):方向取矩形法线,up 取面光源自己的 up 轴,FOV = GetShadowConeAngle(),near 按矩形对角线反推
	glm::mat4 GetLightSpaceMatrix() const;

	// GetLightSpaceMatrix 用到的近/远平面。开放出来是因为阴影写入端要把线性深度归一化交给 EVSM,
	// 两边必须是同一组值(写入端和读取端都从矩阵反推,这里只是给 CPU 侧调试/日志用)
	void GetShadowNearFarPlane(float& nearPlane, float& farPlane) const;

private:
	glm::vec3 _position;
	float _cdIntensity;
	float _radius = 0.0f;
	glm::quat _rotation;
	float _width;
	float _height;
	bool _twoSided;
	float _shadowConeAngle = 150.0f;
	float _shadowEvsmExponent = 5.0f;
	float _shadowPenumbraScale = 1.0f;
	float _shadowNearPlaneScale = 1.0f;
	float _shadowDistance = 15.0f;
	std::shared_ptr<Texture2D> _texture;
};
