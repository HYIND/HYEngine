#pragma once
#include "EngineExport.h"
#include <glm/glm.hpp>
#include "CommonData/AssetGUIDDef.h"
#include <stdint.h>

namespace __LightDataDefault
{
	constexpr inline uint32_t __default_shadow_side = 1024;
	constexpr inline uint32_t __default_cascadeLevel = 4;
	constexpr inline float __default_shadowDistance = 200.0f;
	constexpr inline float __default_cascadeSplitLambda = 0.75f;
	constexpr inline float __default_shadowNormalBias = 1.0f;
	constexpr inline float __default_shadowSlopeBias = 2.0f;

	// ---- 面光源(EVSM 阴影)专属 ----
	// 默认值和 VulkanRenderEngine 侧 AreaLight 的成员初值必须一致(BuiltInCodecs 反序列化缺字段时回落到这里)
	constexpr inline float __default_areaShadowConeAngle = 150.0f;		// 阴影锥角(全角,度)
	constexpr inline float __default_areaShadowEvsmExponent = 5.0f;		// EVSM 矩指数(半影对比度)
	constexpr inline float __default_areaShadowPenumbraScale = 1.0f;	// 半影柔和度倍率
	constexpr inline float __default_areaShadowNearPlaneScale = 1.0f;	// 近平面缩放
	constexpr inline float __default_areaShadowDistance = 100.0f;		// 阴影深度范围(米)

	// 光照衰减阈值(照度低于它算可忽略)与 VulkanRenderEngine 侧 Light.cpp 的 radius_threshold 必须一致
	constexpr inline float __default_lightRadiusThreshold = 0.005f;
	// 点/聚/面光源的默认半径(米)与手动取值下限
	constexpr inline float __default_lightRadius = 300.0f;
	constexpr inline float __min_lightRadius = 0.1f;
}

struct HY_ENGINE_API BaseLightData
{
	glm::vec3 color = glm::vec3(1.0f);

	bool volumeLightEnable = true;
	bool volumeLightEffectByAtmospher = false;
	float volumetricScatteringIntensity = 1.0f;

	bool castShadow = true;
	uint32_t shadowMapSize = __LightDataDefault::__default_shadow_side;
	// 阴影法线偏移（单位：阴影贴图 texel）。接收点沿几何法线外推 texel 世界尺寸 × 该值 × sinθ，
	// 主要解决掠射角的自阴影；texel 尺寸按级联 / 到光源距离自动换算
	float shadowNormalBias = __LightDataDefault::__default_shadowNormalBias;
	// 阴影斜率深度偏移（光栅化 depthBias 的 slopeFactor）。画阴影图时硬件按三角形深度斜率把深度推远，
	// ≥ PCF 半径 + 0.5 才能让 3×3 PCF 外圈共用中心参考深度而不出痘
	float shadowSlopeBias = __LightDataDefault::__default_shadowSlopeBias;
};

struct DirectionalLightData : public BaseLightData
{
	float luxIntensity = 3.5f;

	uint32_t cascadeLevel = __LightDataDefault::__default_cascadeLevel;	//阴影级联
	// 阴影距离（米）：级联只在 [相机近平面, min(相机远平面, 阴影距离)] 内切分，超出部分不算阴影（末尾 10% 渐隐）
	float shadowDistance = __LightDataDefault::__default_shadowDistance;
	// 级联切分比例：0 = 均匀切分，1 = 对数切分（近处更密）
	float cascadeSplitLambda = __LightDataDefault::__default_cascadeSplitLambda;
};

struct PointLightData : public BaseLightData
{
	float cdIntensity = 300.f;

	// 光照范围半径(米,有效范围 >= __min_lightRadius,默认 300)。radiusUseDefault 为 true 时不参与计算(仍记在组件里);
	// 为 false 时直接使用该设定值
	float radius = __LightDataDefault::__default_lightRadius;
	// 勾选 = 使用默认半径(按光强解析),渲染端忽略 radius 数值
	bool radiusUseDefault = true;
};

struct SpotLightData : public BaseLightData
{
	float cdIntensity = 300.f;

	float cutOffAngle = 25.f;
	float outercutOffAngle = 45.f;

	// 光照范围半径(米,有效范围 >= __min_lightRadius,默认 300)。radiusUseDefault 为 true 时忽略;为 false 时使用设定值
	float radius = __LightDataDefault::__default_lightRadius;
	bool radiusUseDefault = true;
};

struct AreaLightData : public BaseLightData
{
	float cdIntensity = 300.f;

	// 光照范围半径(米,有效范围 >= __min_lightRadius,默认 300)。radiusUseDefault 为 true 时忽略;为 false 时使用设定值
	// (注意与下面的 width/height 无关,那是矩形的几何尺寸)
	float radius = __LightDataDefault::__default_lightRadius;
	bool radiusUseDefault = true;

	// 矩形面光源:width/height 为矩形的宽高(米),沿 Transform 的 right/up 轴展开
	float width = 1.0f;
	float height = 1.0f;
	// 双面发光:true 时矩形正反两面都往外发光(灯箱/灯管类);false 时只往 Transform 的朝向(法线正面)发光
	bool twoSided = false;

	// ---------------- 阴影(EVSM 虚拟锥形投影) ----------------
	// 注意这些和 BaseLightData 上的 castShadow/shadowMapSize 是两套东西:
	//   shadowMapSize 对面光源仍然有效,但它改的是 areaAtlas 里子图的分配尺寸 = 细节量;
	//   软硬度由下面的 penumbraScale 决定(半径按子图宽度比例算,所以改尺寸不会偷偷改软硬)。

	// 阴影锥角(全角,度),只决定「阴影能覆盖多宽」,不决定光照范围(LTC 光照永远是法线半球/双面全向)。
	// 默认 150(±75)是 EVSM 前提下取的:再宽边缘 texel 拉伸会开始吃掉细节,再窄又会露出"照亮但无影"的带状区域
	float shadowConeAngle = __LightDataDefault::__default_areaShadowConeAngle;

	// EVSM 矩指数 c:越大半影越锐、浮空遮挡收敛越快;越小越柔但容易漏光。可选区间 [1, 5.5]。
	// 上限是被存储格式钉死的:阴影图存 e^{2c·d} 到 RGBA16F,而 half 的最大值 65504 => 2c ≤ ln(65504) ≈ 11.09 => c ≤ 5.5。
	// 超过之后矩会被 clamp 饱和,远处深度全挤在同一条线上,表现为远端阴影整片消失或反向
	float shadowEvsmExponent = __LightDataDefault::__default_areaShadowEvsmExponent;

	// 半影柔和度倍率:乘在内部按子图宽度算出的模糊半径上。给倍率而不是给 texel 半径,
	// 是因为半径要同时乘子图宽度和灯尺寸,给绝对值没法用(1.0 = 引擎默认换算)
	float shadowPenumbraScale = __LightDataDefault::__default_areaShadowPenumbraScale;

	// 近平面缩放:乘在「半对角线 × 0.02」算出的默认近平面上。
	// 灯贴着墙/物体时,遮挡体会掉进近平面被裁掉、表现为灯附近整片漏光,调大这个能救回来(代价是深度精度)
	float shadowNearPlaneScale = __LightDataDefault::__default_areaShadowNearPlaneScale;

	// 阴影深度范围(米):阴影图从近平面往后画多远。**这是控制漏光的主要开关**,不是光照衰减范围。
	// 面光源的 far 以前取 GetRadius()(光照衰减半径,300cd 的灯 ≈ 138m),而 EVSM 的分辨力靠 exp(c·d) 放大深度差,
	// far 远大于实际遮挡距离时,3m 处的遮挡体和身后 0.5m 的接收点在归一化后只差 0.0036,exp 只差 2%,
	// 切比雪夫上界算出来 0.86 —— 「遮挡体正后方还有 86% 的光」。收到 15m 后同一位置降到 0.06。
	// 可调区间 [2, 100]。调大能看到更远处的阴影,但近处漏光会回来;调小则相反。
	// 名字不用 shadowDistance:BaseLightData 上已经有一个同名字段(方向光的级联距离),
	// 在这里再声明一次会遮蔽基类成员,读写容易踩到错的那个
	float areaShadowDistance = __LightDataDefault::__default_areaShadowDistance;

	AssetGUID textureGUID;
};

enum class LightType :uint32_t {
	Directional = 0,
	Point,
	Spot,
	Area
};
