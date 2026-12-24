#include "vkstdafx.h"
#include "VulkanRenderEngine/Public.h"
#include "VulkanRenderEngine/Base/Light.h"
#include "VulkanRenderEngine/Base/StaticMesh.h"
#include "VulkanRenderEngine/General/RenderHelper.h"
#include "VulkanRenderEngine/Base/Texture2D.h"

constexpr float PI = 3.14159265359;

constexpr float radius_threshold = 0.005f;

static std::vector<glm::vec3> GetFrustumCornersWorldSpace(const glm::mat4& projView)
{
	// 视锥体在 NDC 空间的 8 个顶点转换到世界空间
	const auto inv = glm::inverse(projView);

	std::vector<glm::vec3> frustumCorners;
	for (unsigned int x = 0; x < 2; ++x)
	{
		for (unsigned int y = 0; y < 2; ++y)
		{
			for (unsigned int z = 0; z < 2; ++z)
			{
				const glm::vec4 pt =
					inv * glm::vec4(
						2.0f * x - 1.0f,
						2.0f * y - 1.0f,
						(float)z,
						1.0f);
				frustumCorners.push_back(glm::vec3(pt / pt.w));
			}
		}
	}
	return frustumCorners;
}

Light::Light()
{
}

Light::Light(const glm::vec3& color)
	:_color(glm::max(glm::vec3(0.f), color))
{
}

void Light::SetColor(const glm::vec3& c) {
	_color = c;
}

void Light::SetColor(float r, float g, float b) {
	_color = glm::vec3(r, g, b);
}

void Light::SetColorTemperature(float temp)
{
	_color = Tool::ColorTemperatureToRGB(temp);
}

void Light::SetCastShadow(bool value)
{
	_castShadow = value;
}

void Light::SetShadowMapSize(uint32_t s)
{
	_shadowMapSize = s;
}

void Light::SetVolumeLightEnable(bool value)
{
	volumeLightEnable = value;
}

void Light::SetVolumeLightEffectByAtmospher(bool value)
{
	_volumeLightEffectByAtmospher = value;
}

void Light::SetVolumetricScatteringIntensity(float value)
{
	_volumetricScatteringIntensity = std::max(value, 0.0f);
}

glm::vec3 Light::GetColor() const
{
	return _color;
}

bool Light::GetCastShadow() const
{
	return _castShadow;
}

uint32_t Light::GetShadowMapSize() const
{
	return _shadowMapSize;
}

void Light::SetShadowNormalBias(float texels)
{
	_shadowNormalBias = std::clamp(texels, 0.0f, 8.0f);
}

void Light::SetShadowSlopeBias(float slope)
{
	_shadowSlopeBias = std::clamp(slope, 0.0f, 16.0f);
}

float Light::GetShadowNormalBias() const
{
	return _shadowNormalBias;
}

float Light::GetShadowSlopeBias() const
{
	return _shadowSlopeBias;
}

bool Light::GetVolumeLightEnable() const
{
	return volumeLightEnable;
}

bool Light::GetVolumeLightEffectByAtmospher() const
{
	return _volumeLightEffectByAtmospher;
}

float Light::GetVolumetricScatteringIntensity() const
{
	return _volumetricScatteringIntensity;
}

DirLight::~DirLight()				// 析构函数
{
}

void DirLight::SetDirection(const glm::vec3& dir) {
	_direction = glm::normalize(dir);
}

void DirLight::SetDirection(float x, float y, float z) {
	_direction = glm::normalize(glm::vec3(x, y, z));
}

void DirLight::SetIntensity(float lux)
{
	_luxIntensity = lux;
}

void DirLight::SetCascadeLevel(uint32_t level)
{
	_cascadeLevel = std::max(1u, level);
}

void DirLight::SetShadowDistance(float distance)
{
	_shadowDistance = std::max(distance, 1.0f);
}

void DirLight::SetCascadeSplitLambda(float lambda)
{
	_cascadeSplitLambda = std::clamp(lambda, 0.0f, 1.0f);
}

glm::vec3 DirLight::GetDirection() const {
	return _direction;
}

float DirLight::GetIntensity() const
{
	return _luxIntensity;
}


glm::mat4 DirLight::GetLightSpaceMatrix() const
{
	float virtual_distance = 800.f;
	glm::vec3 center = glm::vec3(0.f);
	glm::vec3 lightPos = center - _direction * virtual_distance;	//平行光虚拟位置
	float near_plane = 0.1f, far_plane = virtual_distance * 2;

	glm::vec3 up = glm::vec3(0.0, 1.0, 0.0);
	if (glm::abs(glm::dot(_direction, up)) > 0.9999f)
		up = glm::vec3(0.0, 0.0, 1.0);	// 视线方向与 Y 轴平行，改用 Z 轴作为 Up

	glm::mat4 lightView = glm::lookAt(lightPos, center, up);
	glm::mat4 lightProjection = vkOrtho(-virtual_distance, virtual_distance, -virtual_distance, virtual_distance, near_plane, far_plane);
	glm::mat4 lightSpaceMatrix = lightProjection * lightView;

	return lightSpaceMatrix;
}

glm::mat4 DirLight::GetLightSpaceMatrixWithFrustumCorners(const glm::mat4& cameraProjection, const glm::mat4& cameraView, glm::vec3* center, float* radius) const
{
	std::vector<glm::vec3> frustumCorners = GetFrustumCornersWorldSpace(cameraProjection * cameraView);
	glm::vec3 frustumCenter = glm::vec3(0.0f);
	for (const auto& corner : frustumCorners) {
		frustumCenter += corner;
	}
	frustumCenter /= frustumCorners.size();

	glm::vec3 up = glm::vec3(0.0, 1.0, 0.0);
	if (glm::abs(glm::dot(_direction, up)) > 0.9999f)
		up = glm::vec3(0.0, 0.0, 1.0);	// 视线方向与 Y 轴平行，改用 Z 轴作为 Up
	glm::mat4 lightView = glm::lookAt(frustumCenter, frustumCenter + _direction, up);

	AABB aabb;

	for (const auto& corner : frustumCorners) {
		glm::vec4 lightSpacePos = lightView * glm::vec4(corner, 1.0f);
		aabb.extend(lightSpacePos);
	}

	// 稍微扩大包围盒，防止边缘裁切（添加一个膨胀系数）
	constexpr float expand = 1.1f;
	glm::vec3 aabbCenter = (aabb.min + aabb.max) * 0.5f;
	glm::vec3 aabbHalfSize = (aabb.max - aabb.min) * 0.5f;
	aabbHalfSize *= expand;
	aabb.min = aabbCenter - aabbHalfSize;
	aabb.max = aabbCenter + aabbHalfSize;

	// 深度范围（光源视空间，lookAt 朝 _direction，所以 +z 指向光源）：
	//   * 背光一侧只要盖住切片本身（接收者都在切片里），留一点余量给法线偏移；
	//   * 朝光一侧要盖住「切片外、但能把影子投进切片」的遮挡物。它和切片大小无关——
	//     原来按切片厚度的倍数算，近处级联切得越细，朝光一侧越短，太阳低时高墙 / 树会被近平面裁掉、
	//     也会被 GPU 视锥剔除掉，影子凭空消失，而且随相机角度变化（切片在光方向上的厚度随角度变）。
	//   正交投影 + D32F 的深度是线性的，范围拉到几百米精度也只有亚毫米级，不需要省。
	constexpr float kMinCasterDistance = 500.0f;	// 朝光一侧至少覆盖的距离（米）
	const float delta = aabb.max.z - aabb.min.z;
	const float casterExtend = std::max({ delta * 5.0f, _shadowDistance * 2.0f, kMinCasterDistance });
	const float receiverPad = std::max(delta * 0.5f, 1.0f);
	const float nearZ = aabb.max.z + casterExtend;	// 朝光一侧（深度 0）
	const float farZ = aabb.min.z - receiverPad;		// 背光一侧（深度 1）

	// 构建正交投影矩阵
	// glm::ortho（右手、深度 0~1）把视空间 z = -zNear 映射到 0、z = -zFar 映射到 1，所以传入取负的距离
	glm::mat4 lightProjection = vkOrtho(
		aabb.min.x, aabb.max.x,
		aabb.min.y, aabb.max.y,
		-nearZ, -farZ
	);


	glm::mat4 lightSpaceMatrix = lightProjection * lightView;

	if (center)
		*center = frustumCenter;
	if (radius)
		*radius = glm::length(aabb.max - aabb.min) / 2.f;
	return lightSpaceMatrix;
}

uint32_t DirLight::GetCascadeLevel() const
{
	return _cascadeLevel;
}

uint32_t DirLight::GetCascadeTileSize(uint32_t index) const
{
	// 与 LightShadowDepthPass 申请 atlas 子图时的表达式逐字一致：前几级按比例递减，
	// 减到一半就夹住（再小下去级联边缘的 texel 拉伸太过）。
	const uint32_t level = std::max(1u, _cascadeLevel);
	const uint32_t maxSize = std::max(1u, _shadowMapSize);
	const uint32_t halfSize = std::max(1u, maxSize / 2);
	const uint32_t i = std::min(index, level - 1);
	return std::max(halfSize, uint32_t((float(level - i) / float(level)) * maxSize));
}

std::vector<CascadeSplit> CalculateCascadeSplit(float fov, float aspect, float nearPlane,
	float farPlane, uint32_t cascadeCount, float lambda)
{
	if (cascadeCount == 0 || nearPlane <= 0.0f || farPlane <= nearPlane)
		return {};

	lambda = std::clamp(lambda, 0.0f, 1.0f);

	std::vector<CascadeSplit> splits;
	splits.reserve(cascadeCount);

	for (uint32_t i = 0; i < cascadeCount; ++i)
	{
		const float t0 = float(i) / float(cascadeCount);
		const float t1 = float(i + 1) / float(cascadeCount);

		const float logN = nearPlane * std::pow(farPlane / nearPlane, t0);
		const float logF = nearPlane * std::pow(farPlane / nearPlane, t1);

		const float uniN = nearPlane + (farPlane - nearPlane) * t0;
		const float uniF = nearPlane + (farPlane - nearPlane) * t1;

		const float n = lambda * logN + (1.0f - lambda) * uniN;
		const float f = lambda * logF + (1.0f - lambda) * uniF;

		splits.push_back({ n, f, vkPerspective(glm::radians(fov), aspect, n, f) });
	}

	return splits;
}

float DirLight::GetShadowDistance() const
{
	return _shadowDistance;
}

float DirLight::GetCascadeSplitLambda() const
{
	return _cascadeSplitLambda;
}

PointLight::~PointLight()				// 析构函数
{
}

void PointLight::SetPosition(const glm::vec3& pos) {
	_position = pos;
}

void PointLight::SetPosition(float x, float y, float z) {
	_position = glm::vec3(x, y, z);
}

void PointLight::SetIntensity(float cd)
{
	_cdIntensity = cd;
}

glm::vec3 PointLight::GetPosition() const {
	return _position;
}

float PointLight::GetIntensity() const
{
	return _cdIntensity;
}

void PointLight::SetRadius(float radius)
{
	_radius = radius;
}

float PointLight::GetRadius() const
{
	// 显式设置了半径(>0)就用设定值;<=0 回落到按光强解析算出的照度衰减半径
	if (_radius > 0.0f)
		return _radius;
	return sqrt(_cdIntensity / (PI * radius_threshold));
}

void SpotLight::Draw(std::shared_ptr<VKWrapper::VKCommandBuffer>& cmd)
{
	//RenderHelp::renderLightCube();
}

SpotLight::~SpotLight()
{
}

void SpotLight::SetPosition(const glm::vec3& pos) {
	_position = pos;
}

void SpotLight::SetPosition(float x, float y, float z) {
	_position = glm::vec3(x, y, z);
}

void SpotLight::SetIntensity(float cd)
{
	_cdIntensity = cd;
}

void SpotLight::SetRadius(float radius)
{
	_radius = radius;
}

void SpotLight::SetDirection(const glm::vec3& dir) {
	_direction = glm::normalize(dir);
}

void SpotLight::SetDirection(float x, float y, float z) {
	_direction = glm::normalize(glm::vec3(x, y, z));
}

void SpotLight::SetCutOffAngle(float cut) {
	_cutOffAngle = cut;
}

void SpotLight::SetOuterCutOffAngle(float outerCut) {
	_outercutOffAngle = outerCut;
}

glm::vec3 SpotLight::GetPosition() const {
	return _position;
}

glm::vec3 SpotLight::GetColor() const
{
	return _color;
}

float SpotLight::GetIntensity() const
{
	return _cdIntensity;
}

glm::vec3 SpotLight::GetDirection() const {
	return _direction;
}

float SpotLight::GetCutOffAngle() const {
	return _cutOffAngle;
}

float SpotLight::GetOuterCutOffAngle() const {
	return _outercutOffAngle;
}

glm::mat4 SpotLight::GetLightSpaceMatrix() const
{
	float near_plane = 0.1f, far_plane = GetRadius();
	glm::mat4 lightProjection = vkPerspective(glm::radians(_outercutOffAngle * 2), 1.0, 0.1f, far_plane);
	glm::vec3 up = glm::vec3(0.0, 1.0, 0.0);
	if (glm::abs(glm::dot(_direction, up)) > 0.9999f)
		up = glm::vec3(0.0, 0.0, 1.0);	// 视线方向与 Y 轴平行，改用 Z 轴作为 Up
	glm::mat4 lightView = glm::lookAt(_position, _position + _direction, up);
	glm::mat4 lightSpaceMatrix = lightProjection * lightView;

	return lightSpaceMatrix;
}

float SpotLight::GetRadius() const
{
	// 显式设置了半径(>0)就用设定值;<=0 回落到按光强解析算出的照度衰减半径
	if (_radius > 0.0f)
		return _radius;
	return sqrt(_cdIntensity / (PI * radius_threshold));
}

DirLight::DirLight(const glm::vec3& direction, const glm::vec3& color, float luxIntensity)
	: Light(color), _direction(glm::normalize(direction)), _luxIntensity(luxIntensity), _cascadeLevel(4)
{
}

DirLight::DirLight(const glm::vec3& direction, float colorTemperature, float luxIntensity)
	: DirLight(direction, Tool::ColorTemperatureToRGB(colorTemperature), luxIntensity)
{
}

PointLight::PointLight(const glm::vec3& position, const glm::vec3& color, float cdIntensity)
	: Light(color), _position(position), _cdIntensity(cdIntensity)
{
}

PointLight::PointLight(const glm::vec3& position, float colorTemperature, float cdIntensity)
	:PointLight(position, Tool::ColorTemperatureToRGB(colorTemperature), cdIntensity)
{
}

SpotLight::SpotLight(const glm::vec3& position, const glm::vec3& direction, float cutOffAngle, float outercutOffAngle, const glm::vec3& color, float cdIntensity)
	: Light(color), _position(position), _cdIntensity(cdIntensity), _direction(glm::normalize(direction)), _cutOffAngle(cutOffAngle), _outercutOffAngle(outercutOffAngle)
{
}

SpotLight::SpotLight(const glm::vec3& position, const glm::vec3& direction, float cutOffAngle, float outercutOffAngle, float colorTemperature, float cdIntensity)
	:SpotLight(position, direction, cutOffAngle, outercutOffAngle, Tool::ColorTemperatureToRGB(colorTemperature), cdIntensity)
{
}

AreaLight::AreaLight(const glm::vec3& position, const glm::quat& rotation, float width, float height, const glm::vec3& color, float cdIntensity, bool twoSided, const std::shared_ptr<Texture2D>& texture)
	: Light(color), _position(position), _cdIntensity(cdIntensity), _rotation(glm::normalize(rotation)), _width(std::max(width, 0.01f)), _height(std::max(height, 0.01f)), _twoSided(twoSided), _texture(texture)
{
}

AreaLight::~AreaLight()
{
}

void AreaLight::SetPosition(const glm::vec3& pos) {
	_position = pos;
}

void AreaLight::SetIntensity(float cd) {
	_cdIntensity = cd;
}

void AreaLight::SetRotation(const glm::quat& rotation) {
	_rotation = glm::normalize(rotation);
}

void AreaLight::SetSize(float width, float height) {
	_width = std::max(width, 0.01f);
	_height = std::max(height, 0.01f);
}

void AreaLight::SetTwoSided(bool value) {
	_twoSided = value;
}

void AreaLight::SetRadius(float radius) {
	_radius = radius;
}

glm::vec3 AreaLight::GetPosition() const {
	return _position;
}

float AreaLight::GetIntensity() const {
	return _cdIntensity;
}

glm::quat AreaLight::GetRotation() const {
	return _rotation;
}

glm::vec3 AreaLight::GetDirection() const {
	return glm::mat3_cast(_rotation) * glm::vec3(0.0f, 0.0f, 1.0f);
}

glm::vec3 AreaLight::GetRight() const {
	return glm::mat3_cast(_rotation) * glm::vec3(1.0f, 0.0f, 0.0f);
}

glm::vec3 AreaLight::GetUp() const {
	return glm::mat3_cast(_rotation) * glm::vec3(0.0f, 1.0f, 0.0f);
}

float AreaLight::GetWidth() const {
	return _width;
}

float AreaLight::GetHeight() const {
	return _height;
}

bool AreaLight::GetTwoSided() const {
	return _twoSided;
}

std::shared_ptr<Texture2D> AreaLight::GetTexture() const {
	return _texture;
}

// 和 SpotLight::GetRadius 同一个公式(光照强度衰减到可忽略程度的距离),只是强度来源换成面光源自己的 _cdIntensity。
// 这是物理衰减半径,不是光源本身的几何尺寸(那个是 _width/_height),两者是不同的概念,只是刚好同名"半径"
float AreaLight::GetRadius() const
{
	// 显式设置了半径(>0)就用设定值;<=0 回落到按光强解析算出的照度衰减半径
	if (_radius > 0.0f)
		return _radius;
	return sqrt(_cdIntensity / (PI * radius_threshold));
}

// 把矩形面光源近似成一个从矩形中心往外看的虚拟锥形光源(和 SpotLight::GetLightSpaceMatrix 同一个套路):
// 方向 = 矩形法线(right x up,和 lightingHelper.comp 里 CalcAreaLight 用的 areaNormal 定义一致)
// up = 面光源自己的 _up 轴(不像 SpotLight 要处理"方向和 Y 轴平行"的退化情况,面光源的 up 轴本身就是明确给定的,没有欠定问题)
//
// 锥角:GetShadowConeAngle(),默认 150 度。这里要说清楚它不是"光照范围":
//   光照走 LTC 解析积分,物理上覆盖整个法线半球(单面灯就是 180 度),和这张阴影图没关系;
//   锥角只决定"阴影能采样到多宽",锥体外的接收点拿不到阴影,只能按受光处理。
//   90 度是 PCSS 时代的上限(再宽边缘 texel 的 tan 级数拉伸会让半影算错);
//   换成 EVSM 之后软硬由「整张子图模糊」决定、不再依赖逐 texel 深度精度,所以能把锥角开到 150 度(±75 度),
//   把"照亮但无影"的带状区域压到几乎看不见。代价是边缘 texel 世界尺寸变大(2m 处约 29mm),
//   表现为远处阴影细节略糊 —— 这是 EVSM 相对 PCSS 的固有取舍,和 HDRP 矩形光一致。
//   单张透视投影到不了 180 度(边缘 texel 尺寸按 tan 发散),真要全覆盖只能 cube / 多视图。
glm::mat4 AreaLight::GetLightSpaceMatrix() const
{
	const glm::vec3 normal = glm::normalize(glm::cross(GetRight(), GetUp()));
	float near_plane, far_plane;
	GetShadowNearFarPlane(near_plane, far_plane);

	glm::mat4 lightProjection = vkPerspective(glm::radians(_shadowConeAngle), 1.0f, near_plane, far_plane);
	glm::mat4 lightView = glm::lookAt(_position, _position + normal, GetUp());
	return lightProjection * lightView;
}

float AreaLight::GetShadowConeAngle() const
{
	return _shadowConeAngle;
}

void AreaLight::SetShadowConeAngle(float degrees)
{
	// 低于 90 度会让覆盖比 PCSS 时代还窄,高于 170 度透视矩阵在边缘几乎退化,两头都夹住
	_shadowConeAngle = glm::clamp(degrees, 90.0f, 170.0f);
}

float AreaLight::GetShadowEvsmExponent() const
{
	return _shadowEvsmExponent;
}

void AreaLight::SetShadowEvsmExponent(float exponent)
{
	// 下界 1:再小矩的区分度就没了,等于硬比较。
	// 上界 5.5 是硬限制,不是拍脑袋:阴影图存 e^{2c·d} 到 RGBA16F,half 最大值 65504 => c ≤ ln(65504)/2 ≈ 5.5。
	// 超了矩会一路饱和,切比雪夫上界失去区分度,远端阴影整片出错(不是变柔和,是变没有)
	_shadowEvsmExponent = glm::clamp(exponent, 1.0f, 5.5f);
}

float AreaLight::GetShadowPenumbraScale() const
{
	return _shadowPenumbraScale;
}

void AreaLight::SetShadowPenumbraScale(float scale)
{
	// 0.25 倍以下基本看不出模糊,4 倍以上模糊半径会一直被 kAreaShadowBlurRadiusMax 夹住(等于失效)
	_shadowPenumbraScale = glm::clamp(scale, 0.25f, 4.0f);
}

float AreaLight::GetShadowNearPlaneScale() const
{
	return _shadowNearPlaneScale;
}

float AreaLight::GetShadowDistance() const
{
	return _shadowDistance;
}

void AreaLight::SetShadowNearPlaneScale(float scale)
{
	// 太小会把矩形自己框进阴影图(自遮挡 acne),太大把 far/near 比拉爆掉深度精度
	_shadowNearPlaneScale = glm::clamp(scale, 0.5f, 4.0f);
}

void AreaLight::SetShadowDistance(float meters)
{
	// 下限 2m:再小连灯自己周围的遮挡体都框不进来,阴影会成片消失。
	// 上限 100m:再远 EVSM 的 exp 已经分不出深度了(等效于不裁剪,回到漏光状态),不如让人显式调大灯的光照范围
	_shadowDistance = glm::clamp(meters, 2.0f, 100.0f);
}

void AreaLight::GetShadowNearFarPlane(float& nearPlane, float& farPlane) const
{
	const float halfDiagonal = 0.5f * glm::sqrt(_width * _width + _height * _height);

	// near 决定"离光源多近的遮挡物还有深度可查"。以前取半对角线(4x2 的灯是 2.24m),理由是"近裁剪面正好框住矩形",
	// 但矩形是发光体、本来就不该出现在阴影图里,框住它没有意义 —— 代价却是 2.24m 以内的遮挡物全被近平面裁掉,
	// 贴墙 / 贴天花板的遮挡物不投影,表现为光源附近整片漏光。
	// 所以按矩形尺寸给一个小比例:留够余量不裁到贴脸几何,又不至于把 far/near 比拉到深度精度不够。
	// _shadowNearPlaneScale 是给美术的出口:灯贴着墙/地面时遮挡体掉进近平面会整片漏影,放大它能把遮挡体拉回视锥内。
	nearPlane = glm::clamp(halfDiagonal * 0.02f * _shadowNearPlaneScale, 0.02f, 2.0f);

	// far 必须按「阴影需要覆盖多远」紧裁,不能沿用光照衰减半径:
	// 300cd 的灯 GetRadius() = sqrt(300/(π·0.005)) ≈ 138m,而这个距离上的深度早就没有任何阴影价值。
	// EVSM 的分辨力 = exp(c·d),d = (z-near)/(far-near);far 从 138m 收到 15m 等于把指数放大 9 倍、
	// 切比雪夫上界从 0.86 降到 0.06 —— 漏光就是被 far 稀释掉的。详见 GetShadowDistance() 的注释。
	// 仍夹在 GetRadius() 以内:光很暗(半径 < shadowDistance)时不该画出比光照范围更远的阴影
	farPlane = glm::clamp(nearPlane + _shadowDistance, nearPlane * 2.0f, glm::max(GetRadius(), nearPlane * 2.0f));
}
