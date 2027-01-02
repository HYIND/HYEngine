#include "SceneCodec/EffectCodec.h"
#include "SceneCodec/BuiltInCodecs.h"
#include "SceneCodec/ComponentCodec.h"
#include "CommonComponent.h"
#include "PlatformRuntimeComponents.h"
#include "Render/Components/SkyBox.h"
#include "VulkanRenderEngine/Base/StaticModel.h"
#include "VulkanRenderEngine/Base/Texture2D.h"
#include <nlohmann/json.hpp>

using Json = nlohmann::json;

using namespace NComponentCodec;

namespace
{

    Json EncodeVec3(const glm::vec3& v)
    {
        return Json{ v.x, v.y, v.z };
    }

    Json EncodeVec2(const glm::vec2& v)
    {
        return Json{ v.x, v.y };
    }

    Json EncodeFloat(const float& v)
    {
        return Json{ v };
    }

    // 统一使用 w, x, y, z 顺序存储四元数。
    Json EncodeQuat(const glm::quat& q)
    {
        return Json{ q.w, q.x, q.y, q.z };
    }

    Json EncodeMat4(const glm::mat4& matrix)
    {
        Json data = Json::array();
        for (int column = 0; column < 4; ++column)
            for (int row = 0; row < 4; ++row)
                data.push_back(matrix[column][row]);
        return data;
    }

    bool DecodeVec3(const Json& j, glm::vec3& v)
    {
        if (!j.is_array() || j.size() != 3)
            return false;

        try
        {
            v = glm::vec3(
                j[0].get<float>(),
                j[1].get<float>(),
                j[2].get<float>());

            return true;
        }
        catch (const Json::exception&)
        {
            return false;
        }
    }

    bool DecodeVec2(const Json& j, glm::vec2& v)
    {
        if (!j.is_array() || j.size() != 2)
            return false;

        try
        {
            v = glm::vec2(
                j[0].get<float>(),
                j[1].get<float>());

            return true;
        }
        catch (const Json::exception&)
        {
            return false;
        }
    }

    bool DecodeMat4(const Json& j, glm::mat4& matrix)
    {
        if (!j.is_array() || j.size() != 16)
            return false;

        try
        {
            for (int column = 0; column < 4; ++column)
                for (int row = 0; row < 4; ++row)
                    matrix[column][row] = j[column * 4 + row].get<float>();
            return true;
        }
        catch (const Json::exception&)
        {
            return false;
        }
    }

    bool DecodeFloat(const Json& j, float& v)
    {
        if (!j.is_array() || j.size() != 1)
            return false;

        try
        {
            v = j[0].get<float>();
            return true;
        }
        catch (const Json::exception&)
        {
            return false;
        }
    }

    bool DecodeQuat(const Json& j, glm::quat& q)
    {
        if (!j.is_array() || j.size() != 4)
            return false;

        try
        {
            q = glm::quat(
                j[0].get<float>(),
                j[1].get<float>(),
                j[2].get<float>(),
                j[3].get<float>());

            return true;
        }
        catch (const Json::exception&)
        {
            return false;
        }
    }

    // ---------------- 2D 枚举 / 颜色 ----------------
    const char* EncodeBlendMode2D(VKRenderContext::BlendMode2D mode)
    {
        switch (mode)
        {
        case VKRenderContext::BlendMode2D::Additive: return "Additive";
        case VKRenderContext::BlendMode2D::Multiply: return "Multiply";
        case VKRenderContext::BlendMode2D::Premultiplied: return "Premultiplied";
        default: return "Alpha";
        }
    }

    VKRenderContext::BlendMode2D DecodeBlendMode2D(const std::string& name)
    {
        if (name == "Additive") return VKRenderContext::BlendMode2D::Additive;
        if (name == "Multiply") return VKRenderContext::BlendMode2D::Multiply;
        if (name == "Premultiplied") return VKRenderContext::BlendMode2D::Premultiplied;
        return VKRenderContext::BlendMode2D::Alpha;
    }

    const char* EncodeSpriteDrawMode(SpriteDrawMode mode)
    {
        return mode == SpriteDrawMode::Sliced ? "Sliced" : "Simple";
    }

    SpriteDrawMode DecodeSpriteDrawMode(const std::string& name)
    {
        return name == "Sliced" ? SpriteDrawMode::Sliced : SpriteDrawMode::Simple;
    }

    const char* EncodeAspectMode2D(VKRenderContext::AspectMode2D mode)
    {
        switch (mode)
        {
        case VKRenderContext::AspectMode2D::Stretch: return "Stretch";
        case VKRenderContext::AspectMode2D::Fill: return "Fill";
        default: return "Fit";
        }
    }

    VKRenderContext::AspectMode2D DecodeAspectMode2D(const std::string& name)
    {
        if (name == "Stretch") return VKRenderContext::AspectMode2D::Stretch;
        if (name == "Fill") return VKRenderContext::AspectMode2D::Fill;
        return VKRenderContext::AspectMode2D::Fit;
    }

    bool DecodeColor4(const Json& j, glm::vec4& color)
    {
        if (!j.is_array() || j.size() != 4)
            return false;
        glm::vec4 value;
        for (int i = 0; i < 4; ++i)
        {
            if (!j[i].is_number())
                return false;
            value[i] = j[i].get<float>();
        }
        color = value;
        return true;
    }


    const char* GetBodyTypeName(Physics::BodyType type)
    {
        switch (type)
        {
        case Physics::BodyType::Static: return "Static";
        case Physics::BodyType::Dynamic: return "Dynamic";
        case Physics::BodyType::Kinematic: return "Kinematic";
        default: throw std::runtime_error("Invalid physics body type");
        }
    }

    bool DecodeBodyType(const Json& value, Physics::BodyType& type)
    {
        if (!value.is_string())
            return false;
        const auto name = value.get<std::string>();
        if (name == "Static") type = Physics::BodyType::Static;
        else if (name == "Dynamic") type = Physics::BodyType::Dynamic;
        else if (name == "Kinematic") type = Physics::BodyType::Kinematic;
        else return false;
        return true;
    }

    const char* GetShapeTypeName(ShapeType type)
    {
        switch (type)
        {
        case ShapeType::Box: return "Box";
        case ShapeType::Sphere: return "Sphere";
        case ShapeType::Capsule: return "Capsule";
        case ShapeType::Cylinder: return "Cylinder";
        case ShapeType::ConvexHull: return "ConvexHull";
        case ShapeType::TriangleMesh: return "TriangleMesh";
        default: throw std::runtime_error("Invalid collision shape type");
        }
    }

    bool DecodeShapeType(const Json& value, ShapeType& type)
    {
        if (!value.is_string())
            return false;
        const auto name = value.get<std::string>();
        if (name == "Box") type = ShapeType::Box;
        else if (name == "Sphere") type = ShapeType::Sphere;
        else if (name == "Capsule") type = ShapeType::Capsule;
        else if (name == "Cylinder") type = ShapeType::Cylinder;
        else if (name == "ConvexHull") type = ShapeType::ConvexHull;
        else if (name == "TriangleMesh") type = ShapeType::TriangleMesh;
        else return false;
        return true;
    }

    bool DecodeFiniteFloat(const Json& value, float& result)
    {
        if (!value.is_number())
            return false;
        result = value.get<float>();
        return std::isfinite(result);
    }

    bool DecodePhysicsVec3(const Json& value, glm::vec3& result)
    {
        if (!value.is_array() || value.size() != 3)
            return false;
        return DecodeFiniteFloat(value[0], result.x)
            && DecodeFiniteFloat(value[1], result.y)
            && DecodeFiniteFloat(value[2], result.z);
    }

    bool IsFinite(const glm::quat& value)
    {
        return std::isfinite(value.w) && std::isfinite(value.x)
            && std::isfinite(value.y) && std::isfinite(value.z);
    }

    bool ValidateChildShape(const CollisionShape::ChildShape& shape, Physics::BodyType bodyType)
    {
        if (!std::isfinite(shape.size.x) || !std::isfinite(shape.size.y) || !std::isfinite(shape.size.z)
            || !std::isfinite(shape.position.x) || !std::isfinite(shape.position.y) || !std::isfinite(shape.position.z)
            || !IsFinite(shape.rotation))
            return false;

        for (const auto& vertex : shape.vertices)
            if (!std::isfinite(vertex.x) || !std::isfinite(vertex.y) || !std::isfinite(vertex.z))
                return false;

        switch (shape.shapeType)
        {
        case ShapeType::Box:
            return shape.size.x >= 0.f && shape.size.y >= 0.f && shape.size.z >= 0.f;
        case ShapeType::Sphere:
            return shape.size.x >= 0.f;
        case ShapeType::Capsule:
            return shape.size.x >= 0.f && shape.size.y >= 0.f;
        case ShapeType::Cylinder:
            return shape.size.x >= 0.f && shape.size.y >= 0.f && shape.size.z >= 0.f;
        case ShapeType::ConvexHull:
            return true;
        case ShapeType::TriangleMesh:
            if (bodyType != Physics::BodyType::Static || shape.vertices.empty()
                || shape.indices.empty() || shape.indices.size() % 3 != 0)
                return false;
            for (unsigned int index : shape.indices)
                if (index >= shape.vertices.size())
                    return false;
            return true;
        default:
            return false;
        }
    }

    Json EncodeChildShape(const CollisionShape::ChildShape& shape)
    {
        Json vertices = Json::array();
        for (const auto& vertex : shape.vertices)
            vertices.push_back(EncodeVec3(vertex));
        Json indices = shape.indices;
        return Json{
            {"type", GetShapeTypeName(shape.shapeType)},
            {"size", EncodeVec3(shape.size)},
            {"position", EncodeVec3(shape.position)},
            {"rotation", EncodeQuat(shape.rotation)},
            {"vertices", std::move(vertices)},
            {"indices", std::move(indices)}
        };
    }

    bool DecodeChildShape(const Json& data, CollisionShape::ChildShape& shape, Physics::BodyType bodyType)
    {
        if (!data.is_object()
            || !data.contains("type")
            || !data.contains("size")
            || !data.contains("position")
            || !data.contains("rotation")
            || !data.contains("vertices") || !data["vertices"].is_array()
            || !data.contains("indices") || !data["indices"].is_array()
            || !DecodeShapeType(data["type"], shape.shapeType)
            || !DecodePhysicsVec3(data["size"], shape.size)
            || !DecodePhysicsVec3(data["position"], shape.position)
            || !DecodeQuat(data["rotation"], shape.rotation)
            || !IsFinite(shape.rotation))
            return false;

        for (const auto& vertexData : data["vertices"])
        {
            glm::vec3 vertex;
            if (!DecodePhysicsVec3(vertexData, vertex))
                return false;
            shape.vertices.push_back(vertex);
        }

        for (const auto& indexData : data["indices"])
        {
            if (!indexData.is_number_integer() && !indexData.is_number_unsigned())
                return false;
            if (!indexData.is_number_unsigned() && indexData.get<int64_t>() < 0)
                return false;
            const uint64_t index = indexData.get<uint64_t>();
            if (index > std::numeric_limits<unsigned int>::max())
                return false;
            shape.indices.push_back(static_cast<unsigned int>(index));
        }

        return ValidateChildShape(shape, bodyType);
    }

    bool ValidatePhysicsSettings(const Physics& physics)
    {
        return std::isfinite(physics.mass) && physics.mass >= 0.f
            && std::isfinite(physics.friction) && physics.friction >= 0.f
            && std::isfinite(physics.rollingFriction) && physics.rollingFriction >= 0.f
            && std::isfinite(physics.restitution) && physics.restitution >= 0.f
            && std::isfinite(physics.stepHeight)
            && std::isfinite(physics.walkSpeed)
            && std::isfinite(physics.jumpSpeed)
            && std::isfinite(physics.maxSlope)
            && std::isfinite(physics.maxPenetrationDepth);
    }
}

namespace
{
    Json KindJson(const char* kind, Json fields = Json::object())
    {
        fields["kind"] = kind;
        return fields;
    }

    std::string ReadKind(const Json& j)
    {
        if (!j.is_object() || !j.contains("kind") || !j["kind"].is_string())
            return {};
        return j["kind"].get<std::string>();
    }

    bool ReadFloat(const Json& j, const char* key, float& out)
    {
        if (!j.is_object() || !j.contains(key) || !j[key].is_number())
            return false;
        out = j[key].get<float>();
        return std::isfinite(out);
    }

    bool ReadInt(const Json& j, const char* key, int& out)
    {
        if (!j.is_object() || !j.contains(key) || !j[key].is_number_integer())
            return false;
        out = j[key].get<int>();
        return true;
    }

    bool ReadVec3(const Json& j, const char* key, glm::vec3& out)
    {
        return j.is_object() && j.contains(key) && DecodeVec3(j[key], out);
    }

    bool ReadQuat(const Json& j, const char* key, glm::quat& out)
    {
        return j.is_object() && j.contains(key) && DecodeQuat(j[key], out);
    }

    // ---------------- 生成器 ----------------

    Json EncodeScaleGenerator(const std::shared_ptr<IScaleGenerator>& generator)
    {
        if (auto* p = dynamic_cast<const RandomScaleGenerator*>(generator.get()))
            return KindJson("Random", { {"min", EncodeVec3(p->min)}, {"max", EncodeVec3(p->max)} });
        if (auto* p = dynamic_cast<const FixedScaleGenerator*>(generator.get()))
            return KindJson("Fixed", { {"scale", EncodeVec3(p->scale)} });
        return nullptr;
    }

    std::shared_ptr<IScaleGenerator> DecodeScaleGenerator(const Json& j)
    {
        const auto kind = ReadKind(j);
        if (kind == "Random")
        {
            glm::vec3 min(1.0f), max(1.0f);
            ReadVec3(j, "min", min);
            ReadVec3(j, "max", max);
            return std::make_shared<RandomScaleGenerator>(min, max);
        }
        if (kind == "Fixed")
        {
            glm::vec3 scale(1.0f);
            ReadVec3(j, "scale", scale);
            return std::make_shared<FixedScaleGenerator>(scale);
        }
        return nullptr;
    }

    Json EncodeColorGenerator(const std::shared_ptr<IColorGenerator>& generator)
    {
        if (auto* p = dynamic_cast<const RandomColorGenerator*>(generator.get()))
            return KindJson("Random", { {"min", EncodeVec3(p->min)}, {"max", EncodeVec3(p->max)} });
        if (auto* p = dynamic_cast<const FixedColorGenerator*>(generator.get()))
            return KindJson("Fixed", { {"color", EncodeVec3(p->color)} });
        return nullptr;
    }

    std::shared_ptr<IColorGenerator> DecodeColorGenerator(const Json& j)
    {
        const auto kind = ReadKind(j);
        if (kind == "Random")
        {
            glm::vec3 min(1.0f), max(1.0f);
            ReadVec3(j, "min", min);
            ReadVec3(j, "max", max);
            return std::make_shared<RandomColorGenerator>(min, max);
        }
        if (kind == "Fixed")
        {
            glm::vec3 color(1.0f);
            ReadVec3(j, "color", color);
            return std::make_shared<FixedColorGenerator>(color);
        }
        return nullptr;
    }

    Json EncodeLifeTimeGenerator(const std::shared_ptr<ILifeTimeGenerator>& generator)
    {
        if (auto* p = dynamic_cast<const RandomLifeTimeGenerator*>(generator.get()))
            return KindJson("Random", { {"min", p->min}, {"max", p->max} });
        if (auto* p = dynamic_cast<const FixedLifeTimeGenerator*>(generator.get()))
            return KindJson("Fixed", { {"lifetime", p->lifetime} });
        return nullptr;
    }

    std::shared_ptr<ILifeTimeGenerator> DecodeLifeTimeGenerator(const Json& j)
    {
        const auto kind = ReadKind(j);
        if (kind == "Random")
        {
            float min = 1.0f, max = 1.0f;
            ReadFloat(j, "min", min);
            ReadFloat(j, "max", max);
            return std::make_shared<RandomLifeTimeGenerator>(min, max);
        }
        if (kind == "Fixed")
        {
            float lifetime = 1.0f;
            ReadFloat(j, "lifetime", lifetime);
            return std::make_shared<FixedLifeTimeGenerator>(lifetime);
        }
        return nullptr;
    }

    Json EncodeOpacityGenerator(const std::shared_ptr<IOpacityGenerator>& generator)
    {
        if (auto* p = dynamic_cast<const RandomOpacityGenerator*>(generator.get()))
            return KindJson("Random", { {"min", p->min}, {"max", p->max} });
        if (auto* p = dynamic_cast<const FixedOpactiyGenerator*>(generator.get()))
            return KindJson("Fixed", { {"opacity", p->opacity} });
        return nullptr;
    }

    std::shared_ptr<IOpacityGenerator> DecodeOpacityGenerator(const Json& j)
    {
        const auto kind = ReadKind(j);
        if (kind == "Random")
        {
            float min = 1.0f, max = 1.0f;
            ReadFloat(j, "min", min);
            ReadFloat(j, "max", max);
            return std::make_shared<RandomOpacityGenerator>(min, max);
        }
        if (kind == "Fixed")
        {
            float opacity = 1.0f;
            ReadFloat(j, "opacity", opacity);
            return std::make_shared<FixedOpactiyGenerator>(opacity);
        }
        return nullptr;
    }

    Json EncodePositionGenerator(const std::shared_ptr<IPositionGenerator>& generator)
    {
        if (dynamic_cast<const PointGenerator*>(generator.get()))
            return KindJson("Point");
        if (auto* p = dynamic_cast<const SphericalGenerator*>(generator.get()))
            return KindJson("Spherical", { {"radius", p->radius} });
        if (auto* p = dynamic_cast<const BallGenerator*>(generator.get()))
            return KindJson("Ball", { {"radius", p->radius} });
        if (auto* p = dynamic_cast<const BoxGenerator*>(generator.get()))
            return KindJson("Box", { {"halfSize", EncodeVec3(p->halfSize)} });
        return nullptr;
    }

    std::shared_ptr<IPositionGenerator> DecodePositionGenerator(const Json& j)
    {
        const auto kind = ReadKind(j);
        if (kind == "Point")
            return std::make_shared<PointGenerator>();
        if (kind == "Spherical")
        {
            float radius = 1.0f;
            ReadFloat(j, "radius", radius);
            return std::make_shared<SphericalGenerator>(radius);
        }
        if (kind == "Ball")
        {
            float radius = 1.0f;
            ReadFloat(j, "radius", radius);
            return std::make_shared<BallGenerator>(radius);
        }
        if (kind == "Box")
        {
            glm::vec3 halfSize(1.0f);
            ReadVec3(j, "halfSize", halfSize);
            return std::make_shared<BoxGenerator>(halfSize);
        }
        return nullptr;
    }

    Json EncodeDirectionGenerator(const std::shared_ptr<IDirectionGenerator>& generator)
    {
        if (auto* p = dynamic_cast<const FixedDirectionConeGenerator*>(generator.get()))
            return KindJson("FixedCone", { {"direction", EncodeVec3(p->direction)}, {"spreadAngle", p->spreadAngle} });
        if (auto* p = dynamic_cast<const FollowEmitterDirectionConeGenerator*>(generator.get()))
            return KindJson("FollowEmitterCone", { {"spreadAngle", p->spreadAngle} });
        if (auto* p = dynamic_cast<const RadialDirectionGenerator*>(generator.get()))
            return KindJson("Radial", { {"spreadAngle", p->spreadAngle} });
        return nullptr;
    }

    std::shared_ptr<IDirectionGenerator> DecodeDirectionGenerator(const Json& j)
    {
        const auto kind = ReadKind(j);
        if (kind == "FixedCone")
        {
            glm::vec3 direction(0.0f, 1.0f, 0.0f);
            float spreadAngle = 0.0f;
            ReadVec3(j, "direction", direction);
            ReadFloat(j, "spreadAngle", spreadAngle);
            if (glm::length(direction) < 1e-6f)
                direction = glm::vec3(0.0f, 1.0f, 0.0f);
            return std::make_shared<FixedDirectionConeGenerator>(direction, spreadAngle);
        }
        if (kind == "FollowEmitterCone")
        {
            float spreadAngle = 0.0f;
            ReadFloat(j, "spreadAngle", spreadAngle);
            return std::make_shared<FollowEmitterDirectionConeGenerator>(spreadAngle);
        }
        if (kind == "Radial")
        {
            float spreadAngle = 0.0f;
            ReadFloat(j, "spreadAngle", spreadAngle);
            return std::make_shared<RadialDirectionGenerator>(spreadAngle);
        }
        return nullptr;
    }

    Json EncodeRotationGenerator(const std::shared_ptr<IRotationGenerator>& generator)
    {
        if (auto* p = dynamic_cast<const FixedRotationGenerator*>(generator.get()))
            return KindJson("Fixed", { {"rotation", EncodeQuat(p->rotation)} });
        if (dynamic_cast<const FollowEmitterRotationGenerator*>(generator.get()))
            return KindJson("FollowEmitter");
        if (dynamic_cast<const FollowVelocityRotationGenerator*>(generator.get()))
            return KindJson("FollowVelocity");
        return nullptr;
    }

    std::shared_ptr<IRotationGenerator> DecodeRotationGenerator(const Json& j)
    {
        const auto kind = ReadKind(j);
        if (kind == "Fixed")
        {
            glm::quat rotation = glm::identity<glm::quat>();
            ReadQuat(j, "rotation", rotation);
            return std::make_shared<FixedRotationGenerator>(rotation);
        }
        if (kind == "FollowEmitter")
            return std::make_shared<FollowEmitterRotationGenerator>();
        if (kind == "FollowVelocity")
            return std::make_shared<FollowVelocityRotationGenerator>();
        return nullptr;
    }

    Json EncodeSpeedGenerator(const std::shared_ptr<ISpeedGenerator>& generator)
    {
        if (auto* p = dynamic_cast<const RandomSpeedGenerator*>(generator.get()))
            return KindJson("Random", { {"min", p->min}, {"max", p->max} });
        if (auto* p = dynamic_cast<const FixedSpeedGenerator*>(generator.get()))
            return KindJson("Fixed", { {"speed", p->speed} });
        return nullptr;
    }

    std::shared_ptr<ISpeedGenerator> DecodeSpeedGenerator(const Json& j)
    {
        const auto kind = ReadKind(j);
        if (kind == "Random")
        {
            float min = 1.0f, max = 1.0f;
            ReadFloat(j, "min", min);
            ReadFloat(j, "max", max);
            return std::make_shared<RandomSpeedGenerator>(min, max);
        }
        if (kind == "Fixed")
        {
            float speed = 1.0f;
            ReadFloat(j, "speed", speed);
            return std::make_shared<FixedSpeedGenerator>(speed);
        }
        return nullptr;
    }

    Json EncodePositionOffsetGenerator(const std::shared_ptr<IPositionOffsetGenerator>& generator)
    {
        if (auto* p = dynamic_cast<const FixedPositionOffsetGenerator*>(generator.get()))
            return KindJson("Fixed", { {"offset", EncodeVec3(p->offset)} });
        if (dynamic_cast<const RadialPositionOffsetGenerator*>(generator.get()))
            return KindJson("Radial");
        return nullptr;
    }

    std::shared_ptr<IPositionOffsetGenerator> DecodePositionOffsetGenerator(const Json& j)
    {
        const auto kind = ReadKind(j);
        if (kind == "Fixed")
        {
            glm::vec3 offset(0.0f);
            ReadVec3(j, "offset", offset);
            return std::make_shared<FixedPositionOffsetGenerator>(offset);
        }
        if (kind == "Radial")
            return std::make_shared<RadialPositionOffsetGenerator>();
        return nullptr;
    }

    // ---------------- 更新器 ----------------

    Json EncodeOpacityUpdater(const std::shared_ptr<IOpacityUpdater>& updater)
    {
        if (auto* p = dynamic_cast<const LinearOpacityUpdater*>(updater.get()))
            return KindJson("Linear", { {"goalOpacity", p->goalOpacity} });
        return nullptr;
    }

    std::shared_ptr<IOpacityUpdater> DecodeOpacityUpdater(const Json& j)
    {
        const auto kind = ReadKind(j);
        if (kind == "Linear")
        {
            float goalOpacity = 0.0f;
            ReadFloat(j, "goalOpacity", goalOpacity);
            return std::make_shared<LinearOpacityUpdater>(goalOpacity);
        }
        return nullptr;
    }

    Json EncodeBaseColorUpdater(const std::shared_ptr<IBaseColorUpdater>& updater)
    {
        if (auto* p = dynamic_cast<const LinearBaseColorUpdater*>(updater.get()))
            return KindJson("Linear", { {"goalColor", EncodeVec3(p->goalColor)} });
        if (auto* p = dynamic_cast<const FireColorUpdater*>(updater.get()))
            return KindJson("Fire", {
                {"innerColor", EncodeVec3(p->innerColor)},
                {"midColor", EncodeVec3(p->midColor)},
                {"outerColor", EncodeVec3(p->outerColor)} });
        return nullptr;
    }

    std::shared_ptr<IBaseColorUpdater> DecodeBaseColorUpdater(const Json& j)
    {
        const auto kind = ReadKind(j);
        if (kind == "Linear")
        {
            glm::vec3 goalColor(1.0f);
            ReadVec3(j, "goalColor", goalColor);
            return std::make_shared<LinearBaseColorUpdater>(goalColor);
        }
        if (kind == "Fire")
        {
            FireColorUpdater defaults;
            glm::vec3 inner = defaults.innerColor;
            glm::vec3 mid = defaults.midColor;
            glm::vec3 outer = defaults.outerColor;
            ReadVec3(j, "innerColor", inner);
            ReadVec3(j, "midColor", mid);
            ReadVec3(j, "outerColor", outer);
            return std::make_shared<FireColorUpdater>(inner, mid, outer);
        }
        return nullptr;
    }

    Json EncodeScaleUpdater(const std::shared_ptr<IScaleUpdater>& updater)
    {
        if (auto* p = dynamic_cast<const LinearScaleUpdater*>(updater.get()))
            return KindJson("Linear", { {"goalScale", EncodeVec3(p->goalScale)} });
        return nullptr;
    }

    std::shared_ptr<IScaleUpdater> DecodeScaleUpdater(const Json& j)
    {
        const auto kind = ReadKind(j);
        if (kind == "Linear")
        {
            glm::vec3 goalScale(1.0f);
            ReadVec3(j, "goalScale", goalScale);
            return std::make_shared<LinearScaleUpdater>(goalScale);
        }
        return nullptr;
    }

    Json EncodeRotationUpdater(const std::shared_ptr<IRotationUpdater>& updater)
    {
        if (dynamic_cast<const FollowVelocityRotationUpdater*>(updater.get()))
            return KindJson("FollowVelocity");
        return nullptr;
    }

    std::shared_ptr<IRotationUpdater> DecodeRotationUpdater(const Json& j)
    {
        const auto kind = ReadKind(j);
        if (kind == "FollowVelocity")
            return std::make_shared<FollowVelocityRotationUpdater>();
        return nullptr;
    }

    Json EncodeAccelerationUpdater(const std::shared_ptr<IAccelerationUpdater>& updater)
    {
        if (dynamic_cast<const NoneAccelerationUpdater*>(updater.get()))
            return KindJson("None");
        if (dynamic_cast<const GravityAccelerationUpdater*>(updater.get()))
            return KindJson("Gravity");
        if (auto* p = dynamic_cast<const LinearAccelerationUpdater*>(updater.get()))
            return KindJson("Linear", {
                {"accelerationDir", EncodeVec3(p->accelerationDir)},
                {"initAccelerationValue", p->initAccelerationValue},
                {"goalAccelerationValue", p->goalAccelerationValue} });
        if (auto* p = dynamic_cast<const PerlinTurbulenceUpdater*>(updater.get()))
            return KindJson("PerlinTurbulence", { {"strength", p->strength}, {"frequency", p->frequency} });
        if (auto* p = dynamic_cast<const FiexedAccelerationUpdater*>(updater.get()))
            return KindJson("Fixed", { {"acceleration", EncodeVec3(p->acceleration)} });
        return nullptr;
    }

    std::shared_ptr<IAccelerationUpdater> DecodeAccelerationUpdater(const Json& j)
    {
        const auto kind = ReadKind(j);
        if (kind == "None")
            return nullptr;		// 空指针就是 None
        if (kind == "Gravity")
            return std::make_shared<GravityAccelerationUpdater>();
        if (kind == "Linear")
        {
            glm::vec3 accelerationDir(0.0f, 1.0f, 0.0f);
            float initAccelerationValue = 0.0f;
            float goalAccelerationValue = 0.0f;
            ReadVec3(j, "accelerationDir", accelerationDir);
            ReadFloat(j, "initAccelerationValue", initAccelerationValue);
            ReadFloat(j, "goalAccelerationValue", goalAccelerationValue);
            if (glm::length(accelerationDir) < 1e-6f)
                accelerationDir = glm::vec3(0.0f, 1.0f, 0.0f);
            return std::make_shared<LinearAccelerationUpdater>(accelerationDir, initAccelerationValue, goalAccelerationValue);
        }
        if (kind == "PerlinTurbulence")
        {
            float strength = 0.5f;
            float frequency = 1.5f;
            ReadFloat(j, "strength", strength);
            ReadFloat(j, "frequency", frequency);
            return std::make_shared<PerlinTurbulenceUpdater>(strength, frequency);
        }
        if (kind == "Fixed")
        {
            glm::vec3 acceleration(0.0f);
            ReadVec3(j, "acceleration", acceleration);
            return std::make_shared<FiexedAccelerationUpdater>(acceleration);
        }
        return nullptr;
    }

    // ---------------- 粒子渲染器 ----------------
    const char* GetParticleFacingName(ParticleFacing facing)
    {
        switch (facing)
        {
        case ParticleFacing::CameraPlane: return "CameraPlane";
        case ParticleFacing::CameraPosition: return "CameraPosition";
        case ParticleFacing::VelocityAligned: return "VelocityAligned";
        case ParticleFacing::AxisLocked: return "AxisLocked";
        default: return "CameraPlane";
        }
    }

    bool DecodeParticleFacing(const Json& value, ParticleFacing& facing)
    {
        if (!value.is_string())
            return false;
        const auto name = value.get<std::string>();
        if (name == "CameraPlane") facing = ParticleFacing::CameraPlane;
        else if (name == "CameraPosition") facing = ParticleFacing::CameraPosition;
        else if (name == "VelocityAligned") facing = ParticleFacing::VelocityAligned;
        else if (name == "AxisLocked") facing = ParticleFacing::AxisLocked;
        else return false;
        return true;
    }

    const char* GetParticleMaskName(ParticleMask mask)
    {
        switch (mask)
        {
        case ParticleMask::None: return "None";
        case ParticleMask::Disc: return "Disc";
        case ParticleMask::SoftDisc: return "SoftDisc";
        default: return "Disc";
        }
    }

    bool DecodeParticleMask(const Json& value, ParticleMask& mask)
    {
        if (!value.is_string())
            return false;
        const auto name = value.get<std::string>();
        if (name == "None") mask = ParticleMask::None;
        else if (name == "Disc") mask = ParticleMask::Disc;
        else if (name == "SoftDisc") mask = ParticleMask::SoftDisc;
        else return false;
        return true;
    }

    const char* GetParticleMeshTypeName(ParticleMeshType meshType)
    {
        switch (meshType)
        {
        case ParticleMeshType::Cube: return "Cube";
        case ParticleMeshType::Sphere: return "Sphere";
        case ParticleMeshType::Custom: return "Custom";
        default: return "Sphere";
        }
    }

    bool DecodeParticleMeshType(const Json& value, ParticleMeshType& meshType)
    {
        if (!value.is_string())
            return false;
        const auto name = value.get<std::string>();
        if (name == "Cube") meshType = ParticleMeshType::Cube;
        else if (name == "Sphere") meshType = ParticleMeshType::Sphere;
        else if (name == "Custom") meshType = ParticleMeshType::Custom;
        else return false;
        return true;
    }

    // 场景里只存 GUID：材质由 SceneCodec 解析成 material，模型由 SceneCodec 解析成 model。
    Json EncodeAssetGuid(const std::shared_ptr<Material>& material, const AssetGUID& cachedGuid)
    {
        if (material)
        {
            const auto& guid = !cachedGuid.empty() ? cachedGuid : material->GetAssetGUID();
            if (!guid.empty())
                return guid;
        }

        if (!cachedGuid.empty())
            return cachedGuid;

        return nullptr;
    }

    Json EncodeAssetGuid(const std::shared_ptr<StaticModel>& model, const AssetGUID& cachedGuid)
    {
        if (model)
        {
            const auto& guid = !cachedGuid.empty() ? cachedGuid : model->GetAssetGUID();
            if (!guid.empty())
                return guid;
        }

        if (!cachedGuid.empty())
            return cachedGuid;

        return nullptr;
    }

    // 渲染器：billboard / 内置 cube / 内置 sphere / 自定义模型
    Json EncodeParticleRenderer(const ParticleRenderer& renderer)
    {
        if (const auto* meshRenderer = std::get_if<ParticleMeshRenderer>(&renderer))
        {
            const bool custom = meshRenderer->meshType == ParticleMeshType::Custom;

            return Json{
                { "type", "Mesh" },
                { "meshType", GetParticleMeshTypeName(meshRenderer->meshType) },
                { "modelGuid", custom ? EncodeAssetGuid(meshRenderer->model, meshRenderer->modelGuid) : Json(nullptr) },
                { "materialGuid", custom ? Json(nullptr) : EncodeAssetGuid(meshRenderer->material, meshRenderer->materialGuid) }
            };
        }

        const auto& billboardRenderer = std::get<ParticleBillboardRenderer>(renderer);

        return Json{
            { "type", "Billboard" },
            { "facing", GetParticleFacingName(billboardRenderer.facing) },
            { "mask", GetParticleMaskName(billboardRenderer.mask) },
            { "materialGuid", EncodeAssetGuid(billboardRenderer.material, billboardRenderer.materialGuid) }
        };
    }

    ParticleRenderer DecodeParticleRenderer(const Json& value)
    {
        if (!value.is_object())
            return ParticleBillboardRenderer{};

        const auto type = value.value("type", std::string("Billboard"));

        if (type == "Mesh")
        {
            ParticleMeshRenderer renderer;

            if (auto it = value.find("meshType"); it != value.end())
                DecodeParticleMeshType(*it, renderer.meshType);

            if (auto it = value.find("modelGuid"); it != value.end() && it->is_string())
                renderer.modelGuid = it->get<std::string>();

            if (auto it = value.find("materialGuid"); it != value.end() && it->is_string())
                renderer.materialGuid = it->get<std::string>();

            return renderer;
        }

        ParticleBillboardRenderer renderer;
        if (auto it = value.find("facing"); it != value.end())
            DecodeParticleFacing(*it, renderer.facing);
        if (auto it = value.find("mask"); it != value.end())
            DecodeParticleMask(*it, renderer.mask);
        if (auto it = value.find("materialGuid"); it != value.end() && it->is_string())
            renderer.materialGuid = it->get<std::string>();
        return renderer;
    }

    Json EncodeEffectMaterial(const EffectMaterialParams& p)
    {
        return Json{
            { "uvScale", EncodeVec2(p.uvScale) }, { "uvOffset", EncodeVec2(p.uvOffset) },
            { "uvSpeed", EncodeVec2(p.uvSpeed) }, { "intensity", p.intensity },
            { "columns", p.columns }, { "rows", p.rows }, { "frameCount", p.frameCount },
            { "fps", p.fps }, { "loop", p.loop }, { "interpolate", p.interpolate },
            { "noiseScale", p.noiseScale }, { "distortion", p.distortion }, { "noiseSpeed", p.noiseSpeed },
            { "dissolveStart", p.dissolveStart }, { "dissolveEnd", p.dissolveEnd }
        };
    }

    bool DecodeEffectMaterial(const Json& j, EffectMaterialParams& p)
    {
        if (!j.is_object())
            return false;
        auto readUV = [&](const char* key, glm::vec2& v) {
            return !j.contains(key) || (DecodeVec2(j[key], v) && std::isfinite(v.x) && std::isfinite(v.y));
        };
        auto readBool = [&](const char* key, bool& v) {
            if (!j.contains(key)) return true;
            if (!j[key].is_boolean()) return false;
            v = j[key].get<bool>();
            return true;
        };
        auto scalar = [&](const char* key, float& v) { return !j.contains(key) || ReadFloat(j, key, v); };
        auto integer = [&](const char* key, int& v) { return !j.contains(key) || ReadInt(j, key, v); };
        return readUV("uvScale", p.uvScale) && readUV("uvOffset", p.uvOffset) && readUV("uvSpeed", p.uvSpeed)
            && scalar("intensity", p.intensity) && p.intensity >= 0
            && integer("columns", p.columns) && p.columns >= 1 && p.columns <= 256
            && integer("rows", p.rows) && p.rows >= 1 && p.rows <= 256
            && integer("frameCount", p.frameCount) && p.frameCount >= 0 && p.frameCount <= p.columns * p.rows
            && scalar("fps", p.fps) && p.fps >= 0 && readBool("loop", p.loop) && readBool("interpolate", p.interpolate)
            && scalar("noiseScale", p.noiseScale) && p.noiseScale > 0
            && scalar("distortion", p.distortion) && scalar("noiseSpeed", p.noiseSpeed)
            && scalar("dissolveStart", p.dissolveStart) && p.dissolveStart >= 0 && p.dissolveStart <= 1
            && scalar("dissolveEnd", p.dissolveEnd) && p.dissolveEnd >= 0 && p.dissolveEnd <= 1;
    }

    const char* GetParticleBlendModeName(ParticleBlendMode blendMode)
    {
        switch (blendMode)
        {
        case ParticleBlendMode::Additive: return "Additive";
        case ParticleBlendMode::AlphaBlend: return "AlphaBlend";
        default: return "Additive";
        }
    }

    bool DecodeParticleBlendMode(const Json& value, ParticleBlendMode& blendMode)
    {
        if (!value.is_string())
            return false;
        const auto name = value.get<std::string>();
        if (name == "Additive") blendMode = ParticleBlendMode::Additive;
        else if (name == "AlphaBlend") blendMode = ParticleBlendMode::AlphaBlend;
        else return false;
        return true;
    }
}

static Json EncodeSimulation(const EmitterParams& p)
{
    return Json{
        { "emitRate", p.emitRate },
        { "emitRateJitter", p.emitRateJitter },
        { "maxParticles", p.maxParticles },
        { "burstAmount", p.burstAmount },
        { "burstCount", p.burstCount },
        { "burstInterval", p.burstInterval },
        { "warmupTime", p.warmupTime },
        { "scaleGenerator", EncodeScaleGenerator(p.scaleGenerator) },
        { "colorGenerator", EncodeColorGenerator(p.colorGenerator) },
        { "lifeTimeGenerator", EncodeLifeTimeGenerator(p.lifeTimeGenerator) },
        { "opacityGenerator", EncodeOpacityGenerator(p.opacityGenerator) },
        { "positionGenerator", EncodePositionGenerator(p.posGenerator) },
        { "directionGenerator", EncodeDirectionGenerator(p.dirGenerator) },
        { "speedGenerator", EncodeSpeedGenerator(p.speedGenerator) },
        { "rotationGenerator", EncodeRotationGenerator(p.rotGenerator) },
        { "positionOffsetGenerator", EncodePositionOffsetGenerator(p.posOffsetGenerator) },
        { "opacityUpdater", EncodeOpacityUpdater(p.opacityUpdater) },
        { "baseColorUpdater", EncodeBaseColorUpdater(p.baseColorUpdater) },
        { "scaleUpdater", EncodeScaleUpdater(p.scaleUpdater) },
        { "rotationUpdater", EncodeRotationUpdater(p.rotationUpdater) },
        { "localAccelerationUpdater", EncodeAccelerationUpdater(p.localAccelerationUpdater) },
        { "worldAccelerationUpdater", EncodeAccelerationUpdater(p.worldAccelerationUpdater) }
    };
}

static void DecodeSimulation(const Json& data, EmitterParams& p)
{
    ReadFloat(data, "emitRate", p.emitRate);
    ReadFloat(data, "emitRateJitter", p.emitRateJitter);
    // 旧场景没有这个字段：保持默认值 10000
    ReadInt(data, "maxParticles", p.maxParticles);
    p.maxParticles = std::max(p.maxParticles, 0);
    ReadInt(data, "burstAmount", p.burstAmount);
    ReadInt(data, "burstCount", p.burstCount);
    ReadFloat(data, "burstInterval", p.burstInterval);
    ReadFloat(data, "warmupTime", p.warmupTime);

    p.scaleGenerator = DecodeScaleGenerator(data.value("scaleGenerator", Json()));
    p.colorGenerator = DecodeColorGenerator(data.value("colorGenerator", Json()));
    p.lifeTimeGenerator = DecodeLifeTimeGenerator(data.value("lifeTimeGenerator", Json()));
    p.opacityGenerator = DecodeOpacityGenerator(data.value("opacityGenerator", Json()));
    p.posGenerator = DecodePositionGenerator(data.value("positionGenerator", Json()));
    p.dirGenerator = DecodeDirectionGenerator(data.value("directionGenerator", Json()));
    p.speedGenerator = DecodeSpeedGenerator(data.value("speedGenerator", Json()));
    p.rotGenerator = DecodeRotationGenerator(data.value("rotationGenerator", Json()));
    p.posOffsetGenerator = DecodePositionOffsetGenerator(data.value("positionOffsetGenerator", Json()));
    p.opacityUpdater = DecodeOpacityUpdater(data.value("opacityUpdater", Json()));
    p.baseColorUpdater = DecodeBaseColorUpdater(data.value("baseColorUpdater", Json()));
    p.scaleUpdater = DecodeScaleUpdater(data.value("scaleUpdater", Json()));
    p.rotationUpdater = DecodeRotationUpdater(data.value("rotationUpdater", Json()));
    p.localAccelerationUpdater = DecodeAccelerationUpdater(data.value("localAccelerationUpdater", Json()));
    p.worldAccelerationUpdater = DecodeAccelerationUpdater(data.value("worldAccelerationUpdater", Json()));

}

Json NEffectCodec::Encode(const EffectDefinition& definition)
{
    Json emitters = Json::array();
    for (const auto& e : definition.emitters)
    {
        Json modules = Json::array(), renderers = Json::array();
        for (const auto& m : e.modules)
            modules.push_back({ {"kind", int(m.kind)}, {"enabled", m.enabled},
                {"vector", EncodeVec3(m.vector)}, {"amount", m.amount} });
        for (const auto& r : e.renderers)
            renderers.push_back({ {"kind", int(r.kind)}, {"enabled", r.enabled},
                {"renderer", EncodeParticleRenderer(r.renderer)}, {"effectMaterial", EncodeEffectMaterial(r.effectMaterial)},
                {"blendMode", GetParticleBlendModeName(r.blendMode)}, {"end", EncodeVec3(r.end)},
                {"tint", EncodeVec3(r.tint)}, {"width", r.width}, {"radius", r.radius},
                {"turns", r.turns}, {"segments", r.segments} });
        emitters.push_back({ {"name", e.name}, {"enabled", e.enabled}, {"loop", e.loop}, {"single", e.single},
            {"delay", e.delay}, {"duration", e.duration}, {"offset", EncodeVec3(e.offset)},
            {"simulation", EncodeSimulation(e.particles)}, {"modules", modules}, {"renderers", renderers} });
    }
    return Json{ {"version", 1}, {"emitters", emitters} };
}

static bool DecodeOutput(const Json& data, EffectRenderer& p)
{
    if (!data.is_object()) return false;
    const int kind = data.value("kind", 0);
    if (kind < 0 || kind > int(EffectRendererKind::Ring)) return false;
    p.kind = EffectRendererKind(kind);
    p.enabled = data.value("enabled", true);
    p.renderer = DecodeParticleRenderer(data.value("renderer", Json()));
    if (data.contains("effectMaterial") && !DecodeEffectMaterial(data["effectMaterial"], p.effectMaterial)) return false;
    if (data.contains("blendMode") && !DecodeParticleBlendMode(data["blendMode"], p.blendMode)) return false;
    ReadVec3(data, "end", p.end);
    ReadVec3(data, "tint", p.tint);
    ReadFloat(data, "width", p.width);
    ReadFloat(data, "radius", p.radius);
    ReadFloat(data, "turns", p.turns);
    ReadInt(data, "segments", p.segments);
    return true;
}

bool NEffectCodec::Decode(const Json& data, EffectDefinition& out)
try
{
    if (!data.is_object()) return false;
    EffectDefinition result;
    if (!data.contains("emitters"))
    {
        if (!data.contains("emitRate") && !data.contains("positionGenerator") && !data.contains("renderer")) return false;
        auto& e = result.emitters.front();
        DecodeSimulation(data, e.particles);
        if (!DecodeOutput(data, e.renderers.front())) return false;
    }
    else
    {
        if (data.value("version", 1) != 1 || !data["emitters"].is_array()) return false;
        result.emitters.clear();
        for (const auto& item : data["emitters"])
        {
            if (!item.at("simulation").is_object() || !item.at("modules").is_array() || !item.at("renderers").is_array()) return false;
            auto& e = result.emitters.emplace_back();
            e.name = item.value("name", e.name);
            e.enabled = item.value("enabled", true);
            e.loop = item.value("loop", false);
            e.single = item.value("single", false);
            e.delay = item.value("delay", 0.f);
            e.duration = item.value("duration", 0.f);
            ReadVec3(item, "offset", e.offset);
            DecodeSimulation(item.at("simulation"), e.particles);
            for (const auto& node : item.at("modules"))
            {
                const int kind = node.value("kind", -1);
                if (kind < 0 || kind > int(EffectModuleKind::Fade)) return false;
                auto& m = e.modules.emplace_back();
                m.kind = EffectModuleKind(kind);
                m.enabled = node.value("enabled", true);
                m.amount = node.value("amount", 1.f);
                ReadVec3(node, "vector", m.vector);
            }
            e.renderers.clear();
            for (const auto& node : item.at("renderers"))
                if (!DecodeOutput(node, e.renderers.emplace_back())) return false;
        }
    }
    out = std::move(result);
    return true;
}
catch (const Json::exception&) { return false; }

std::vector<NComponentCodec::ComponentCodec> NBuiltInCodecs::GenerateBuiltInCodecs()
{
    std::vector<ComponentCodec> result;

    result.push_back(GenerateComponentCodec<Controller>(
        "engine.controller",
        "Controller",
        [](const Controller& controller) {
            return Json{
                { "yaw", controller.yaw },
                { "pitch", controller.pitch },
                { "mouseSensitivity", controller.mouseSensitivity }
            };
        },
        [](Controller& controller, const Json& data) {
            float yaw, pitch, mouseSensitivity;
            if (!data.is_object()
                || !DecodeFiniteFloat(data.value("yaw", Json()), yaw)
                || !DecodeFiniteFloat(data.value("pitch", Json()), pitch)
                || !DecodeFiniteFloat(data.value("mouseSensitivity", Json()), mouseSensitivity)
                || mouseSensitivity < 0.f)
                return false;
            controller.yaw = yaw;
            controller.pitch = pitch;
            controller.mouseSensitivity = mouseSensitivity;
            return true;
        }));

    result.push_back(GenerateComponentCodec<AudioSource>(
        "engine.audioSource",
        "Audio Source",
        [](const AudioSource& source) {
            return Json{
                { "audioGuid", source.audioGuid },
                { "autoplay", source.autoplay },
                { "isLooping", source.isLooping },
                { "channel", source.channel },
                { "volume", source.volume },
                { "pitch", source.pitch },
                { "is3D", source.is3D },
                { "minDistance", source.minDistance },
                { "maxDistance", source.maxDistance },
                { "rolloffFactor", source.rolloffFactor },
                { "innerAngle", source.innerAngle },
                { "innerVolume", source.innerVolume },
                { "innerLPF", source.innerLPF },
                { "innerReverb", source.innerReverb },
                { "outerAngle", source.outerAngle },
                { "outerVolume", source.outerVolume },
                { "outerLPF", source.outerLPF },
                { "outerReverb", source.outerReverb },
                { "occlusionLPF", source.occlusionLPF }
            };
        },
        [](AudioSource& source, const Json& data) {
            if (!data.is_object()) return false;
            source.audioGuid = data.value("audioGuid", std::string{});
            source.autoplay = data.value("autoplay", source.autoplay);
            source.isLooping = data.value("isLooping", source.isLooping);
            source.channel = data.value("channel", source.channel);
            source.volume = data.value("volume", source.volume);
            source.pitch = data.value("pitch", source.pitch);
            source.is3D = data.value("is3D", source.is3D);
            source.minDistance = data.value("minDistance", source.minDistance);
            source.maxDistance = data.value("maxDistance", source.maxDistance);
            source.rolloffFactor = data.value("rolloffFactor", source.rolloffFactor);
            source.innerAngle = data.value("innerAngle", source.innerAngle);
            source.innerVolume = data.value("innerVolume", source.innerVolume);
            source.innerLPF = data.value("innerLPF", source.innerLPF);
            source.innerReverb = data.value("innerReverb", source.innerReverb);
            source.outerAngle = data.value("outerAngle", source.outerAngle);
            source.outerVolume = data.value("outerVolume", source.outerVolume);
            source.outerLPF = data.value("outerLPF", source.outerLPF);
            source.outerReverb = data.value("outerReverb", source.outerReverb);
            source.occlusionLPF = data.value("occlusionLPF", source.occlusionLPF);
            source.info.reset();
            source.status = std::make_shared<AudioStatusProxy>();
            return true;
        },
        {}, {}, {}, 1,
        std::vector<ComponentProperty>{
            MakeComponentProperty<AudioSource, bool>("autoplay", "Autoplay", &AudioSource::autoplay, EditorPropertyKind::Boolean),
            MakeComponentProperty<AudioSource, bool>("isLooping", "Looping", &AudioSource::isLooping, EditorPropertyKind::Boolean),
            MakeComponentProperty<AudioSource, float>("volume", "Volume", &AudioSource::volume, EditorPropertyKind::Float, false, 0.0, 1.0, 0.01),
            MakeComponentProperty<AudioSource, float>("pitch", "Pitch", &AudioSource::pitch, EditorPropertyKind::Float, false, 0.01, 4.0, 0.01),
            MakeComponentProperty<AudioSource, bool>("is3D", "3D Spatialization", &AudioSource::is3D, EditorPropertyKind::Boolean),
            MakeComponentProperty<AudioSource, float>("minDistance", "Min Distance", &AudioSource::minDistance, EditorPropertyKind::Float, false, 0.0, 100000.0, 0.1),
            MakeComponentProperty<AudioSource, float>("maxDistance", "Max Distance", &AudioSource::maxDistance, EditorPropertyKind::Float, false, 0.0, 100000.0, 0.1),
            MakeComponentProperty<AudioSource, float>("rolloffFactor", "Rolloff", &AudioSource::rolloffFactor, EditorPropertyKind::Float, false, 0.0, 10.0, 0.01)
        }));

    result.push_back(GenerateComponentCodec<CameraComponent>(
        "engine.camera",
        "Camera",
        [](const CameraComponent& component) {
            if (!std::isfinite(component.fov) || !std::isfinite(component.nearPlane) || !std::isfinite(component.farPlane)
                || !std::isfinite(component.worldUp.x) || !std::isfinite(component.worldUp.y) || !std::isfinite(component.worldUp.z)
                )
                throw std::runtime_error("Invalid camera state");
            return Json{
                { "worldUp", EncodeVec3(component.worldUp) },
                { "fov", EncodeFloat(component.fov) },
                { "nearPlane", EncodeFloat(component.nearPlane) },
                { "farPlane", EncodeFloat(component.farPlane) },
                { "firstPersonFov", EncodeFloat(component.firstPersonFov) },
                { "firstPersonScale", EncodeFloat(component.firstPersonScale) },
                { "enableOverlay", component.enableOverlay }
            };
        },
        [](CameraComponent& component, const Json& data) {
            glm::vec3 wroldUp;
            float fov, nearPlane, farPlane;
            if (!data.is_object()
                || !data.contains("worldUp") || !DecodePhysicsVec3(data["worldUp"], wroldUp)
                || !data.contains("fov") || !DecodeFloat(data["fov"], fov)
                || !data.contains("nearPlane") || !DecodeFloat(data["nearPlane"], nearPlane)
                || !data.contains("farPlane") || !DecodeFloat(data["farPlane"], farPlane)
                )
                return false;
            component.worldUp = wroldUp;
            component.fov = fov;
            component.nearPlane = nearPlane;
            component.farPlane = farPlane;

            // 第一人称叠加层（可选字段，老场景缺省为"不启用"）
            component.firstPersonFov = 0.0f;
            component.firstPersonScale = 1.0f;
            if (data.contains("firstPersonFov"))
            {
                float firstPersonFov = 0.0f;
                if (!DecodeFloat(data["firstPersonFov"], firstPersonFov))
                    return false;
                component.firstPersonFov = firstPersonFov;
            }
            if (data.contains("firstPersonScale"))
            {
                float firstPersonScale = 1.0f;
                if (!DecodeFloat(data["firstPersonScale"], firstPersonScale))
                    return false;
                component.firstPersonScale = firstPersonScale;
            }
            component.enableOverlay = RenderOverlayDef::AllViews;
            if (data.contains("enableOverlay"))
            {
                if (!data["enableOverlay"].is_number_unsigned())
                    return false;
                component.enableOverlay = data["enableOverlay"].get<uint32_t>();
            }
            return true;
        }));

    result.push_back(GenerateComponentCodec<Movement>(
        "engine.movement",
        "Movement",
        [](const Movement& movement) { return Json{ { "canJump", movement.canJump } }; },
        [](Movement& movement, const Json& data) {
            if (!data.is_object() || !data.contains("canJump") || !data["canJump"].is_boolean())
                return false;
            movement.canJump = data["canJump"].get<bool>();
            return true;
        }));

    result.push_back(GenerateComponentCodec<PlayerInput>(
        "engine.player_input",
        "PlayerInput",
        [](const PlayerInput&) { return Json::object(); },
        [](PlayerInput&, const Json& data) { return data.is_object(); }));

    result.push_back(GenerateComponentCodec<TagCurrentControl>(
        "engine.tag_current_control",
        "TagCurrentControl",
        [](const TagCurrentControl&) { return Json::object(); },
        [](TagCurrentControl&, const Json& data) { return data.is_object(); }));

    result.push_back(GenerateComponentCodec<TagFreeCamera>(
        "engine.tag_free_camera",
        "FreeCamera",
        [](const TagFreeCamera& component) { return Json{ { "velocity", component.velocity } }; },
        [](TagFreeCamera& component, const Json& data) {
            float velocity = 0.f;
            if (!data.is_object() || !data.contains("velocity") || !DecodeFiniteFloat(data["velocity"], velocity) || velocity < 0.f)
                return false;
            component.velocity = velocity;
            return true;
        }));

    result.push_back(GenerateComponentCodec<TagMainCamera>(
        "engine.tag_main_camera",
        "TagMainCamera",
        [](const TagMainCamera&) { return Json::object(); },
        [](TagMainCamera&, const Json& data) { return data.is_object(); }));

    result.push_back(GenerateComponentCodec<CameraFollow>(
        "gameplay.camera_follow",
        "CameraFollow",
        [](const CameraFollow& follow) {
            return Json{ { "target", follow.target ? std::to_string(follow.target.getId()) : std::string{} },
        { "offset", EncodeVec3(follow.offset) },{ "smoothSpeed", follow.smoothSpeed },
        { "firstPersonControl", follow.firstPersonControl } };
        },
        [](CameraFollow& follow, const Json& data) {
            return data.is_object() && data.contains("target") && data["target"].is_string()
                && data.contains("offset") && DecodeVec3(data["offset"], follow.offset)
                && data.contains("smoothSpeed") && DecodeFiniteFloat(data["smoothSpeed"], follow.smoothSpeed)
                && data.contains("firstPersonControl") && data["firstPersonControl"].is_boolean()
                && (follow.firstPersonControl = data["firstPersonControl"].get<bool>(), true);
        },
        {}, {},
        [](CameraFollow& follow, const Json& data, const std::unordered_map<std::string, Entity>& entities) {
            const auto key = data.at("target").get<std::string>();
            if (key.empty()) { follow.target = Entity{}; return true; }
            auto found = entities.find(key);
            if (found == entities.end()) return false;
            follow.target = found->second;
            return true;
        }));

    ComponentEditorBehavior transformEditorBehavior;
    transformEditorBehavior.removable = false;
    result.push_back(GenerateComponentCodec<Transform>(
        "engine.transform",
        "Local Transform",
        [](const Transform& transform) {
            return Json{
                { "position", EncodeVec3(transform.position) },
                { "rotation", EncodeQuat(transform.rotation) },
                { "scale", EncodeVec3(transform.scale) }
            };
        },
        [](Transform& transform, const Json& data) {
            if (!data.is_object() || !data.contains("position") || !data.contains("rotation") || !data.contains("scale"))
                return false;
            const auto& position = data.at("position");
            const auto& rotation = data.at("rotation");
            const auto& scale = data.at("scale");

            if (!DecodeVec3(position, transform.position)
                || !DecodeQuat(rotation, transform.rotation)
                || !DecodeVec3(scale, transform.scale)
                )
                return false;

            return true;
        }, {}, {}, {}, 1, {}, transformEditorBehavior));

    result.push_back(GenerateComponentCodec<Transform2D>(
        "engine.transform2D",
        "Transform2D",
        [](const Transform2D& transform) {
            return Json{
                { "position", EncodeVec2(transform.position) },
                { "rotation", EncodeFloat(transform.rotation) },
                { "scale", EncodeVec2(transform.scale) }
            };
        },
        [](Transform2D& transform, const Json& data) {
            if (!data.is_object() || !data.contains("position") || !data.contains("rotation") || !data.contains("scale"))
                return false;
            const auto& position = data.at("position");
            const auto& rotation = data.at("rotation");
            const auto& scale = data.at("scale");

            if (!DecodeVec2(position, transform.position)
                || !DecodeFloat(rotation, transform.rotation)
                || !DecodeVec2(scale, transform.scale)
                )
                return false;

            return true;
        }));

    // ---------------- 2D ----------------
    // 资产引用都存 GUID；运行时句柄由 Render2DResourceSystem 解析，不进场景文件
    result.push_back(GenerateComponentCodec<Sprite>(
        "engine.sprite",
        "Sprite",
        [](const Sprite& sprite) {
            return Json{
                { "visible", sprite.visible },
                { "layer", sprite.layer },
                { "order", sprite.internalZOrder },
                { "offset", EncodeVec2(sprite.offset) },
                { "spriteGuid", sprite.spriteGuid.empty() ? Json(nullptr) : Json(sprite.spriteGuid) },
                { "region", sprite.region },
                { "size", EncodeVec2(sprite.size) },
                { "overridePivot", sprite.overridePivot },
                { "pivot", EncodeVec2(sprite.pivot) },
                { "color", Json{ sprite.color.r, sprite.color.g, sprite.color.b, sprite.color.a } },
                { "flipX", sprite.flipX },
                { "flipY", sprite.flipY },
                { "drawMode", EncodeSpriteDrawMode(sprite.drawMode) },
                { "blend", EncodeBlendMode2D(sprite.blend) }
            };
        },
        [](Sprite& sprite, const Json& data) {
            if (!data.is_object())
                return false;
            sprite.visible = data.value("visible", true);
            sprite.layer = data.value("layer", 0);
            sprite.internalZOrder = data.value("order", 0);
            if (auto it = data.find("offset"); it != data.end()) DecodeVec2(*it, sprite.offset);
            if (auto it = data.find("spriteGuid"); it != data.end())
                sprite.spriteGuid = it->is_string() ? it->get<std::string>() : AssetGUID();
            sprite.region = data.value("region", std::string());
            if (auto it = data.find("size"); it != data.end()) DecodeVec2(*it, sprite.size);
            sprite.overridePivot = data.value("overridePivot", false);
            if (auto it = data.find("pivot"); it != data.end()) DecodeVec2(*it, sprite.pivot);
            if (auto it = data.find("color"); it != data.end()) DecodeColor4(*it, sprite.color);
            sprite.flipX = data.value("flipX", false);
            sprite.flipY = data.value("flipY", false);
            sprite.drawMode = DecodeSpriteDrawMode(data.value("drawMode", std::string("Simple")));
            sprite.blend = DecodeBlendMode2D(data.value("blend", std::string("Alpha")));
            return true;
        }));

    result.push_back(GenerateComponentCodec<AnimatedImagePlayer>(
        "engine.animated_image_player",
        "Animated Image Player",
        [](const AnimatedImagePlayer& player) {
            return Json{
                { "visible", player.visible },
                { "layer", player.layer },
                { "order", player.internalZOrder },
                { "offset", EncodeVec2(player.offset) },
                { "imageGuid", player.imageGuid.empty() ? Json(nullptr) : Json(player.imageGuid) },
                { "playing", player.playing },
                { "loopCount", player.loopCount },
                { "speed", player.speed },
                { "time", player.time },
                { "size", EncodeVec2(player.size) },
                { "pivot", EncodeVec2(player.pivot) },
                { "color", Json{ player.color.r, player.color.g, player.color.b, player.color.a } },
                { "flipX", player.flipX },
                { "flipY", player.flipY },
                { "blend", EncodeBlendMode2D(player.blend) }
            };
        },
        [](AnimatedImagePlayer& player, const Json& data) {
            if (!data.is_object())
                return false;
            player.visible = data.value("visible", true);
            player.layer = data.value("layer", 0);
            player.internalZOrder = data.value("order", 0);
            if (auto it = data.find("offset"); it != data.end()) DecodeVec2(*it, player.offset);
            if (auto it = data.find("imageGuid"); it != data.end())
                player.imageGuid = it->is_string() ? it->get<std::string>() : AssetGUID();
            player.playing = data.value("playing", true);
            player.loopCount = data.value("loopCount", 0);
            player.speed = data.value("speed", 1.0f);
            player.time = std::max(0.0f, data.value("time", 0.0f));
            if (auto it = data.find("size"); it != data.end()) DecodeVec2(*it, player.size);
            if (auto it = data.find("pivot"); it != data.end()) DecodeVec2(*it, player.pivot);
            if (auto it = data.find("color"); it != data.end()) DecodeColor4(*it, player.color);
            player.flipX = data.value("flipX", false);
            player.flipY = data.value("flipY", false);
            player.blend = DecodeBlendMode2D(data.value("blend", std::string("Alpha")));
            player.finished = false;
            return true;
        }));

    result.push_back(GenerateComponentCodec<Camera2D>(
        "engine.camera2D",
        "Camera 2D",
        [](const Camera2D& camera) {
            return Json{
                { "designSize", EncodeVec2(camera.designSize) },
                { "zoom", camera.zoom },
                { "aspectMode", EncodeAspectMode2D(camera.aspectMode) },
                { "pixelSnap", camera.pixelSnap },
                { "primary", camera.primary },
                { "priority", camera.priority }
            };
        },
        [](Camera2D& camera, const Json& data) {
            if (!data.is_object())
                return false;
            if (auto it = data.find("designSize"); it != data.end()) DecodeVec2(*it, camera.designSize);
            camera.designSize = glm::max(camera.designSize, glm::vec2(1.0f));
            camera.zoom = std::max(data.value("zoom", 1.0f), 1e-4f);
            camera.aspectMode = DecodeAspectMode2D(data.value("aspectMode", std::string("Fit")));
            camera.pixelSnap = data.value("pixelSnap", false);
            camera.primary = data.value("primary", true);
            camera.priority = data.value("priority", 0);
            return true;
        }));

    result.push_back(GenerateComponentCodec<Script>(
        "engine.script",
        "Script",
        [](const Script& script) {
            Json data = nullptr;
            if (script.data)
            {
                data = {
                    { "scriptGuid", script.data->scriptGuid }
                };
            }
            return Json{
                { "enabled", script.enabled },
                { "data", std::move(data) }
            };
        },
        [](Script& script, const Json& data) {
            if (!data.is_object()
                || !data.contains("enabled") || !data["enabled"].is_boolean()
                || !data.contains("data"))
                return false;

            const auto& sourceData = data["data"];
            if (sourceData.is_null())
                script.data.reset();
            else
            {
                if (!sourceData.is_object()
                    || !sourceData.contains("scriptGuid") || !sourceData["scriptGuid"].is_string())
                    return false;

                script.data = std::make_shared<ScriptSourceData>();
                script.data->scriptGuid = sourceData["scriptGuid"].get<std::string>();
            }

            script.enabled = data["enabled"].get<bool>();
            script.needReload = true;
            return true;
        }
        , {}, {}, {}, 1, {},
        ComponentEditorBehavior{
            .remove =
            [](Entity entity) -> bool
            {
                auto* world = entity.getWorld();
                if (!world)
                    return false;

                bool result = world && world->removeComponentByTypeID(entity, ComponentType<Script>::getId());
                if (entity.hasComponent<ScriptRuntime>())
                    result &= world->removeComponentByTypeID(entity, ComponentType<ScriptRuntime>::getId());
                  return result;
            }
        }
    ));

    result.push_back(GenerateComponentCodec<UIView>(
        "engine.uiview",
        "UI View",
        [](const UIView& view) {
            return Json{
                { "documentGuid", view.documentGuid },
                { "viewName", view.viewName },
                { "layer", view.layer },
                { "capturesInput", view.capturesInput },
                { "enabled", view.enabled }
            };
        },
        [](UIView& view, const Json& data) {
            if (!data.is_object())
                return false;

            view.documentGuid = data.value("documentGuid", AssetGUID());
            // 老场景没有 viewName：存成空串（无名视图），不猜名字，免得串到别的视图上。
            view.viewName = data.value("viewName", std::string());
            view.layer = data.value("layer", 0);
            view.capturesInput = data.value("capturesInput", true);
            view.enabled = data.value("enabled", true);
            view.needReload = true;
            return true;
        },
        // 属性面板里 UIView 有自己的绘制器（Editor/source/include/PropertiesHelper.inl 的
        // DrawComponent<UIView>），viewName 就在那里编辑，所以这里不再列 editorProperties ——
        // 列了也不会被调用（自定义绘制器优先），只会变成两份真话。
        {}, {}, {}, 1,
        std::vector<ComponentProperty>{},
        ComponentEditorBehavior{
            .add =
            [](Entity entity)
            {
                if (entity && !entity.hasComponent<UIView>())
                    entity.addComponent<UIView>();
            },
            .remove =
            [](Entity entity) -> bool
            {
                auto* world = entity.getWorld();
                if (!world)
                    return false;

                bool result = world->removeComponentByTypeID(entity, ComponentType<UIView>::getId());
                if (entity.hasComponent<UIViewRuntime>())
                    result &= world->removeComponentByTypeID(entity, ComponentType<UIViewRuntime>::getId());
                return result;
            }
        }
    ));

    result.push_back(GenerateComponentCodec<Physics>(
        "engine.physics",
        "Physics",
        [](const Physics& physics) {
            if (!ValidatePhysicsSettings(physics))
                throw std::runtime_error("Invalid physics settings");

            Json children = Json::array();
            for (const auto& child : physics.collisionShape.children)
            {
                if (!child || !ValidateChildShape(*child, physics.bodyType))
                    throw std::runtime_error("Invalid physics collision shape");
                children.push_back(EncodeChildShape(*child));
            }

            return Json{
                { "bodyType", GetBodyTypeName(physics.bodyType) },
                { "mass", physics.mass },
                { "friction", physics.friction },
                { "rollingFriction", physics.rollingFriction },
                { "restitution", physics.restitution },
                { "isSensor", physics.isSensor },
                { "fixedRotation", physics.fixedRotation },
                { "isBullet", physics.isBullet },
                { "allowSleep", physics.allowSleep },
                { "isCharacter", physics.isCharacter },
                { "stepHeight", physics.stepHeight },
                { "walkSpeed", physics.walkSpeed },
                { "jumpSpeed", physics.jumpSpeed },
                { "maxSlope", physics.maxSlope },
                { "maxPenetrationDepth", physics.maxPenetrationDepth },
                { "collisionShapes", std::move(children) }
            };
        },
        [](Physics& physics, const Json& data) {
            if (!data.is_object()
                || !data.contains("bodyType")
                || !data.contains("isSensor") || !data["isSensor"].is_boolean()
                || !data.contains("fixedRotation") || !data["fixedRotation"].is_boolean()
                || !data.contains("isBullet") || !data["isBullet"].is_boolean()
                || !data.contains("allowSleep") || !data["allowSleep"].is_boolean()
                || !data.contains("isCharacter") || !data["isCharacter"].is_boolean()
                || !data.contains("collisionShapes") || !data["collisionShapes"].is_array())
                return false;

            Physics decoded;
            if (!DecodeBodyType(data["bodyType"], decoded.bodyType)
                || !DecodeFiniteFloat(data.value("mass", Json()), decoded.mass)
                || !DecodeFiniteFloat(data.value("friction", Json()), decoded.friction)
                || !DecodeFiniteFloat(data.value("rollingFriction", Json()), decoded.rollingFriction)
                || !DecodeFiniteFloat(data.value("restitution", Json()), decoded.restitution)
                || !DecodeFiniteFloat(data.value("stepHeight", Json()), decoded.stepHeight)
                || !DecodeFiniteFloat(data.value("walkSpeed", Json()), decoded.walkSpeed)
                || !DecodeFiniteFloat(data.value("jumpSpeed", Json()), decoded.jumpSpeed)
                || !DecodeFiniteFloat(data.value("maxSlope", Json()), decoded.maxSlope)
                || !DecodeFiniteFloat(data.value("maxPenetrationDepth", Json()), decoded.maxPenetrationDepth)
                || !ValidatePhysicsSettings(decoded))
                return false;

            decoded.isSensor = data["isSensor"].get<bool>();
            decoded.fixedRotation = data["fixedRotation"].get<bool>();
            decoded.isBullet = data["isBullet"].get<bool>();
            decoded.allowSleep = data["allowSleep"].get<bool>();
            decoded.isCharacter = data["isCharacter"].get<bool>();
            for (const auto& childData : data["collisionShapes"])
            {
                auto child = std::make_shared<CollisionShape::ChildShape>();
                if (!DecodeChildShape(childData, *child, decoded.bodyType))
                    return false;
                decoded.collisionShape.children.push_back(std::move(child));
            }

            physics = std::move(decoded);
            return true;
        }
        , {}, {}, {}, 1, {},
        ComponentEditorBehavior{
            .remove =
            [](Entity entity) -> bool
            {
                auto* world = entity.getWorld();
                if (!world)
                    return false;

                bool result = world && world->removeComponentByTypeID(entity, ComponentType<Physics>::getId());
                if (entity.hasComponent<PhysicsRuntime>())
                    result &= world->removeComponentByTypeID(entity, ComponentType<PhysicsRuntime>::getId());
                return result;
            }
        }
    ));

    result.push_back(GenerateComponentCodec<RenderStaticModel>(
        "engine.render_static_model",
        "Render StaticModel",
        [](const RenderStaticModel& renderModel) {
            Json modelGuid = nullptr;
            if (renderModel.model)
            {
                if (renderModel.model->GetAssetGUID().empty())
                    throw std::runtime_error("RenderStaticModel has no asset GUID");
                modelGuid = renderModel.model->GetAssetGUID();
            }
            Json materials = Json::array();
            if (renderModel.model)
            {
                const auto& meshInfos = renderModel.model->GetMeshInfos();
                for (uint32_t index = 0; index < meshInfos.size(); ++index)
                {
                    const auto& material = meshInfos[index].material;
                    if (!material)
                        continue;

                    const auto& guid = material->GetAssetGUID();
                    Json record = { { "index", index },{ "guid", guid } };
                    if (guid.empty())
                    {
                        const auto properties = material->GetProperties();
                        record["properties"] = {
                            { "albedo", EncodeVec3(properties.albedo) },
                            { "metallic", properties.metallic },
                            { "roughness", properties.roughness },
                            { "ambientOcclusion", properties.ambientOcclusion },
                            { "opacity", properties.opacity },
                            { "ior", properties.IOR },
                            { "emissionColor", EncodeVec3(properties.emissionColor) },
                            { "emissionStrength", properties.emissionStrength },
                            { "alphaMode", static_cast<uint32_t>(properties.alphamode) },
                            { "maskThreshold", properties.maskthreshold },
                            { "twoSided", properties.twosided },
                            { "uvScale", EncodeVec2(properties.uvScale) },
                            { "uvOffset", EncodeVec2(properties.uvOffset) }
                        };
                    }
                    materials.push_back(std::move(record));
                }
            }

            return Json{
                { "enabled", renderModel.visible },
                { "overlayTarget", renderModel.overlayTarget },
                { "trans", EncodeMat4(renderModel.trans) },
                { "modelGuid", std::move(modelGuid) },
                { "materials", std::move(materials) }
            };
        },
        [](RenderStaticModel& renderModel, const Json& data) {
            if (!data.is_object()
                || !data.contains("enabled") || !data["enabled"].is_boolean()
                || !data.contains("trans")
                || !data.contains("modelGuid"))
                return false;

            const auto& modelGuid = data["modelGuid"];
            if (!modelGuid.is_null() && !modelGuid.is_string())
                return false;
            if (!DecodeMat4(data["trans"], renderModel.trans))
                return false;

            renderModel.visible = data["enabled"].get<bool>();
            renderModel.overlayTarget = RenderOverlayDef::SceneView;
            if (data.contains("overlayTarget"))
            {
                if (!data["overlayTarget"].is_number_unsigned())
                    return false;
                renderModel.overlayTarget = data["overlayTarget"].get<uint32_t>();
            }
            renderModel.materialOverrides.clear();
            if (data.contains("materials"))
            {
                if (!data["materials"].is_array())
                    return false;
                for (const auto& record : data["materials"])
                {
                    if (!record.is_object()
                        || !record.contains("index") || !record["index"].is_number_unsigned()
                        || !record.contains("guid"))
                        return false;
                    const uint32_t index = record["index"].get<uint32_t>();
                    const auto& guidJson = record["guid"];
                    if (!guidJson.is_string())
                        return false;
                    const auto guid = guidJson.get<std::string>();
                    if (!guid.empty())
                    {
                        renderModel.materialOverrides[index] = ModelMaterialOverride::FromAsset(guid);
                        continue;
                    }
                    if (!record.contains("properties") || !record["properties"].is_object())
                        return false;

                    const auto& p = record["properties"];
                    MaterialProperties properties;
                    uint32_t alphaMode = 0;
                    if (!p.contains("albedo") || !DecodeVec3(p["albedo"], properties.albedo)
                        || !p.contains("emissionColor") || !DecodeVec3(p["emissionColor"], properties.emissionColor)
                        || !p.contains("metallic") || !DecodeFiniteFloat(p["metallic"], properties.metallic)
                        || !p.contains("roughness") || !DecodeFiniteFloat(p["roughness"], properties.roughness)
                        || !p.contains("ambientOcclusion") || !DecodeFiniteFloat(p["ambientOcclusion"], properties.ambientOcclusion)
                        || !p.contains("opacity") || !DecodeFiniteFloat(p["opacity"], properties.opacity)
                        || !p.contains("ior") || !DecodeFiniteFloat(p["ior"], properties.IOR)
                        || !p.contains("emissionStrength") || !DecodeFiniteFloat(p["emissionStrength"], properties.emissionStrength)
                        || !p.contains("alphaMode") || !p["alphaMode"].is_number_unsigned()
                        || !p.contains("maskThreshold") || !DecodeFiniteFloat(p["maskThreshold"], properties.maskthreshold)
                        || !p.contains("twoSided") || !p["twoSided"].is_boolean())
                        return false;
                    alphaMode = p["alphaMode"].get<uint32_t>();
                    if (alphaMode > static_cast<uint32_t>(AlphaMode::Blend))
                        return false;
                    properties.alphamode = static_cast<AlphaMode>(alphaMode);
                    properties.twosided = p["twoSided"].get<bool>();
                    if (p.contains("uvScale") && !DecodeVec2(p["uvScale"], properties.uvScale))
                        return false;
                    if (p.contains("uvOffset") && !DecodeVec2(p["uvOffset"], properties.uvOffset))
                        return false;
                    renderModel.materialOverrides[index] = ModelMaterialOverride::FromProperties(properties);
                }
            }
            if (modelGuid.is_null())
                renderModel.model.reset();
            else
            {
                const auto guid = modelGuid.get<std::string>();
                if (guid.empty())
                    return false;
                renderModel.model = std::make_shared<StaticModel>();
                renderModel.model->SetAssetGUID(guid);
            }
            return true;
        }));

    result.push_back(GenerateComponentCodec<RenderSkinnedModel>(
        "engine.render_skinned_model",
        "Render SkinnedModel",
        [](const RenderSkinnedModel& renderModel) {
            Json modelGuid = nullptr;
            if (renderModel.model)
            {
                if (renderModel.model->GetAssetGUID().empty())
                    throw std::runtime_error("RenderSkinnedModel has no asset GUID");
                modelGuid = renderModel.model->GetAssetGUID();
            }

            Json materials = Json::array();
            if (renderModel.model)
            {
                const auto& meshInfos = renderModel.model->GetMeshInfos();
                for (uint32_t index = 0; index < meshInfos.size(); ++index)
                {
                    const auto& material = meshInfos[index].material;
                    if (!material)
                        continue;

                    const auto& guid = material->GetAssetGUID();
                    Json record = { { "index", index },{ "guid", guid } };
                    if (guid.empty())
                    {
                        const auto properties = material->GetProperties();
                        record["properties"] = {
                            { "albedo", EncodeVec3(properties.albedo) },
                            { "metallic", properties.metallic },
                            { "roughness", properties.roughness },
                            { "ambientOcclusion", properties.ambientOcclusion },
                            { "opacity", properties.opacity },
                            { "ior", properties.IOR },
                            { "emissionColor", EncodeVec3(properties.emissionColor) },
                            { "emissionStrength", properties.emissionStrength },
                            { "alphaMode", static_cast<uint32_t>(properties.alphamode) },
                            { "maskThreshold", properties.maskthreshold },
                            { "twoSided", properties.twosided },
                            { "uvScale", EncodeVec2(properties.uvScale) },
                            { "uvOffset", EncodeVec2(properties.uvOffset) }
                        };
                    }
                    materials.push_back(std::move(record));
                }
            }

            return Json{
                { "enabled", renderModel.visible },
                { "overlayTarget", renderModel.overlayTarget },
                { "trans", EncodeMat4(renderModel.trans) },
                { "modelGuid", std::move(modelGuid) },
                { "materials", std::move(materials) }
            };
        },
        [](RenderSkinnedModel& renderModel, const Json& data) {
            if (!data.is_object()
                || !data.contains("enabled") || !data["enabled"].is_boolean()
                || !data.contains("trans")
                || !data.contains("modelGuid"))
                return false;

            const auto& modelGuid = data["modelGuid"];
            if (!modelGuid.is_null() && !modelGuid.is_string())
                return false;
            if (!DecodeMat4(data["trans"], renderModel.trans))
                return false;

            renderModel.visible = data["enabled"].get<bool>();
            renderModel.overlayTarget = RenderOverlayDef::SceneView;
            if (data.contains("overlayTarget"))
            {
                if (!data["overlayTarget"].is_number_unsigned())
                    return false;
                renderModel.overlayTarget = data["overlayTarget"].get<uint32_t>();
            }

            renderModel.materialOverrides.clear();
            if (data.contains("materials"))
            {
                if (!data["materials"].is_array())
                    return false;
                for (const auto& record : data["materials"])
                {
                    if (!record.is_object()
                        || !record.contains("index") || !record["index"].is_number_unsigned()
                        || !record.contains("guid"))
                        return false;
                    const uint32_t index = record["index"].get<uint32_t>();
                    const auto& guidJson = record["guid"];
                    if (!guidJson.is_string())
                        return false;
                    const auto guid = guidJson.get<std::string>();
                    if (!guid.empty())
                    {
                        renderModel.materialOverrides[index] = ModelMaterialOverride::FromAsset(guid);
                        continue;
                    }
                    if (!record.contains("properties") || !record["properties"].is_object())
                        return false;

                    const auto& p = record["properties"];
                    MaterialProperties properties;
                    uint32_t alphaMode = 0;
                    if (!p.contains("albedo") || !DecodeVec3(p["albedo"], properties.albedo)
                        || !p.contains("emissionColor") || !DecodeVec3(p["emissionColor"], properties.emissionColor)
                        || !p.contains("metallic") || !DecodeFiniteFloat(p["metallic"], properties.metallic)
                        || !p.contains("roughness") || !DecodeFiniteFloat(p["roughness"], properties.roughness)
                        || !p.contains("ambientOcclusion") || !DecodeFiniteFloat(p["ambientOcclusion"], properties.ambientOcclusion)
                        || !p.contains("opacity") || !DecodeFiniteFloat(p["opacity"], properties.opacity)
                        || !p.contains("ior") || !DecodeFiniteFloat(p["ior"], properties.IOR)
                        || !p.contains("emissionStrength") || !DecodeFiniteFloat(p["emissionStrength"], properties.emissionStrength)
                        || !p.contains("alphaMode") || !p["alphaMode"].is_number_unsigned()
                        || !p.contains("maskThreshold") || !DecodeFiniteFloat(p["maskThreshold"], properties.maskthreshold)
                        || !p.contains("twoSided") || !p["twoSided"].is_boolean())
                        return false;
                    alphaMode = p["alphaMode"].get<uint32_t>();
                    if (alphaMode > static_cast<uint32_t>(AlphaMode::Blend))
                        return false;
                    properties.alphamode = static_cast<AlphaMode>(alphaMode);
                    properties.twosided = p["twoSided"].get<bool>();
                    // 旧场景没有 uvScale / uvOffset：缺省保留 1 / 0
                    if (p.contains("uvScale") && !DecodeVec2(p["uvScale"], properties.uvScale))
                        return false;
                    if (p.contains("uvOffset") && !DecodeVec2(p["uvOffset"], properties.uvOffset))
                        return false;
                    renderModel.materialOverrides[index] = ModelMaterialOverride::FromProperties(properties);
                }
            }

            if (modelGuid.is_null())
                renderModel.model.reset();
            else
            {
                const auto guid = modelGuid.get<std::string>();
                if (guid.empty())
                    return false;
                renderModel.model = std::make_shared<SkinnedModel>();
                renderModel.model->SetAssetGUID(guid);
            }
            return true;
        }));

    result.push_back(GenerateComponentCodec<AnimationController>(
        "engine.animation_controller",
        "Animation Controller",
        [](const AnimationController& ctrl) {
            return Json{
                { "skeleton", ctrl.skeletonGuid },
                { "graph", ctrl.graphGuid }
            };
        },
        [](AnimationController& ctrl, const Json& data) {
            if (!data.is_object())
                return false;

            ctrl.skeleton.reset();
            ctrl.graph.reset();
            ctrl.clips.clear();
            ctrl.runtime.Reset(nullptr);
            ctrl.skeletonGuid = data.value("skeleton", std::string());
            ctrl.graphGuid = data.value("graph", std::string());
            return true;
        }));

    result.push_back(GenerateComponentCodec<RenderLight>(
        "engine.render_light",
        "RenderLight",
        // Encode
        [](const RenderLight& light) -> Json {
            Json data;

            switch (light.type)
            {
            case LightType::Directional:
            {
                const auto* d = light.GetData<DirectionalLightData>();
                if (!d) return Json{};

                data = {
                    { "color", EncodeVec3(d->color) },
                    { "luxIntensity", d->luxIntensity },
                    { "volumetricScatteringIntensity", d->volumetricScatteringIntensity },
                    { "volumeLightEnable", d->volumeLightEnable },
                    { "volumeLightEffectByAtmospher", d->volumeLightEffectByAtmospher },
                    { "castShadow", d->castShadow },
                    { "cascadeLevel", d->cascadeLevel },
                    { "shadowDistance", d->shadowDistance },
                    { "cascadeSplitLambda", d->cascadeSplitLambda },
                    { "shadowMapSize", d->shadowMapSize },
                    { "shadowNormalBias", d->shadowNormalBias },
                    { "shadowSlopeBias", d->shadowSlopeBias }
                };
                break;
            }

            case LightType::Area:
            {
                const auto* d = light.GetData<AreaLightData>();
                if (!d) return Json{};

                data = {
                    { "color", EncodeVec3(d->color) },
                    { "cdIntensity", d->cdIntensity },
                    { "volumetricScatteringIntensity", d->volumetricScatteringIntensity },
                    { "volumeLightEnable", d->volumeLightEnable },
                    { "volumeLightEffectByAtmospher", d->volumeLightEffectByAtmospher },
                    { "width", d->width },
                    { "height", d->height },
                    { "twoSided", d->twoSided },
                    { "radius", d->radius },
                    { "radiusUseDefault", d->radiusUseDefault },
                    { "castShadow", d->castShadow },
                    { "shadowMapSize", d->shadowMapSize },
                    { "shadowNormalBias", d->shadowNormalBias },
                    { "shadowSlopeBias", d->shadowSlopeBias },
                    { "shadowConeAngle", d->shadowConeAngle },
                    { "shadowEvsmExponent", d->shadowEvsmExponent },
                    { "shadowPenumbraScale", d->shadowPenumbraScale },
                    { "shadowNearPlaneScale", d->shadowNearPlaneScale },
                    { "areaShadowDistance", d->areaShadowDistance },
                    { "textureGUID", d->textureGUID }
                };
                break;
            }

            case LightType::Point:
            {
                const auto* d = light.GetData<PointLightData>();
                if (!d) return Json{};

                data = {
                    { "color", EncodeVec3(d->color) },
                    { "cdIntensity", d->cdIntensity },
                    { "volumetricScatteringIntensity", d->volumetricScatteringIntensity },
                    { "volumeLightEnable", d->volumeLightEnable },
                    { "volumeLightEffectByAtmospher", d->volumeLightEffectByAtmospher },
                    { "radius", d->radius },
                    { "radiusUseDefault", d->radiusUseDefault },
                    { "castShadow", d->castShadow },
                    { "shadowMapSize", d->shadowMapSize },
                    { "shadowNormalBias", d->shadowNormalBias },
                    { "shadowSlopeBias", d->shadowSlopeBias }
                };
                break;
            }

            case LightType::Spot:
            {
                const auto* d = light.GetData<SpotLightData>();
                if (!d) return Json{};

                data = {
                    { "color", EncodeVec3(d->color) },
                    { "cdIntensity", d->cdIntensity },
                    { "volumetricScatteringIntensity", d->volumetricScatteringIntensity },
                    { "volumeLightEnable", d->volumeLightEnable },
                    { "volumeLightEffectByAtmospher", d->volumeLightEffectByAtmospher },
                    { "cutOffAngle", d->cutOffAngle },
                    { "outercutOffAngle", d->outercutOffAngle },
                    { "radius", d->radius },
                    { "radiusUseDefault", d->radiusUseDefault },
                    { "castShadow", d->castShadow },
                    { "shadowMapSize", d->shadowMapSize },
                    { "shadowNormalBias", d->shadowNormalBias },
                    { "shadowSlopeBias", d->shadowSlopeBias }
                };
                break;
            }

            default:
                return Json{};
            }

            return {
                { "type", static_cast<uint32_t>(light.type) },
                { "renderCube", light.renderCube },
                { "data", std::move(data) }
            };
        },

        // Decode
        [](RenderLight& light, const Json& json) -> bool {
            if (!json.is_object()
                || !json.contains("type")
                || !json.contains("data")
                || !json.contains("renderCube"))
            {
                return false;
            }

            if (!json["type"].is_number_unsigned())
            {
                return false;
            }

            const uint32_t type = json["type"].get<uint32_t>();
            const auto& data = json["data"];

            if (!data.is_object())
                return false;

            switch (static_cast<LightType>(type))
            {
            case LightType::Directional:
            {
                DirectionalLightData d{};

                if (!data.contains("color")
                    || !DecodeVec3(data["color"], d.color))
                    return false;

                d.luxIntensity = data.at("luxIntensity").get<float>();
                d.volumetricScatteringIntensity =
                    data.at("volumetricScatteringIntensity").get<float>();
                d.volumeLightEnable = data.value("volumeLightEnable", true);
                d.volumeLightEffectByAtmospher = data.value("volumeLightEffectByAtmospher", false);
                d.castShadow = data.at("castShadow").get<bool>();
                d.cascadeLevel = data.at("cascadeLevel").get<uint32_t>();
                // 旧场景没有这两个字段，用默认值
                d.shadowDistance = data.value("shadowDistance", __LightDataDefault::__default_shadowDistance);
                d.cascadeSplitLambda = data.value("cascadeSplitLambda", __LightDataDefault::__default_cascadeSplitLambda);
                d.shadowMapSize = data.at("shadowMapSize").get<uint32_t>();
                d.shadowNormalBias = data.value("shadowNormalBias", __LightDataDefault::__default_shadowNormalBias);
                d.shadowSlopeBias = data.value("shadowSlopeBias", __LightDataDefault::__default_shadowSlopeBias);

                light = RenderLight(d);
                break;
            }

            case LightType::Point:
            {
                PointLightData d{};

                if (!data.contains("color")
                    || !DecodeVec3(data["color"], d.color))
                    return false;

                d.color = glm::vec3(
                    data["color"][0].get<float>(),
                    data["color"][1].get<float>(),
                    data["color"][2].get<float>());

                d.cdIntensity = data.at("cdIntensity").get<float>();
                d.volumetricScatteringIntensity =
                    data.at("volumetricScatteringIntensity").get<float>();
                d.volumeLightEnable = data.value("volumeLightEnable", true);
                d.volumeLightEffectByAtmospher = data.value("volumeLightEffectByAtmospher", false);
                d.castShadow = data.at("castShadow").get<bool>();
                d.shadowMapSize = data.at("shadowMapSize").get<uint32_t>();
                d.shadowNormalBias = data.value("shadowNormalBias", __LightDataDefault::__default_shadowNormalBias);
                d.shadowSlopeBias = data.value("shadowSlopeBias", __LightDataDefault::__default_shadowSlopeBias);
                // 老场景没有 radius：默认 0 = 按光强自动解析，行为和以前一致
                d.radius = data.value("radius", __LightDataDefault::__default_lightRadius);
                d.radiusUseDefault = data.value("radiusUseDefault", true);

                light = RenderLight(d);
                break;
            }

            case LightType::Spot:
            {
                SpotLightData d{};

                if (!data.contains("color")
                    || !DecodeVec3(data["color"], d.color))
                    return false;

                d.color = glm::vec3(
                    data["color"][0].get<float>(),
                    data["color"][1].get<float>(),
                    data["color"][2].get<float>());

                d.cdIntensity = data.at("cdIntensity").get<float>();
                d.volumetricScatteringIntensity =
                    data.at("volumetricScatteringIntensity").get<float>();
                d.volumeLightEnable = data.value("volumeLightEnable", true);
                d.volumeLightEffectByAtmospher = data.value("volumeLightEffectByAtmospher", false);
                d.cutOffAngle = data.at("cutOffAngle").get<float>();
                d.outercutOffAngle = data.at("outercutOffAngle").get<float>();
                d.castShadow = data.at("castShadow").get<bool>();
                d.shadowMapSize = data.at("shadowMapSize").get<uint32_t>();
                d.shadowNormalBias = data.value("shadowNormalBias", __LightDataDefault::__default_shadowNormalBias);
                d.shadowSlopeBias = data.value("shadowSlopeBias", __LightDataDefault::__default_shadowSlopeBias);
                d.radius = data.value("radius", __LightDataDefault::__default_lightRadius);
                d.radiusUseDefault = data.value("radiusUseDefault", true);

                light = RenderLight(d);
                break;
            }

            case LightType::Area:
            {
                AreaLightData d{};

                if (!data.contains("color")
                    || !DecodeVec3(data["color"], d.color))
                    return false;

                d.cdIntensity = data.at("cdIntensity").get<float>();
                d.volumetricScatteringIntensity =
                    data.at("volumetricScatteringIntensity").get<float>();
                d.volumeLightEnable = data.value("volumeLightEnable", true);
                d.volumeLightEffectByAtmospher = data.value("volumeLightEffectByAtmospher", false);
                d.width = data.value("width", 1.0f);
                d.height = data.value("height", 1.0f);
                d.twoSided = data.value("twoSided", false);
                d.castShadow = data.at("castShadow").get<bool>();
                d.shadowMapSize = data.at("shadowMapSize").get<uint32_t>();
                d.shadowNormalBias = data.value("shadowNormalBias", __LightDataDefault::__default_shadowNormalBias);
                d.shadowSlopeBias = data.value("shadowSlopeBias", __LightDataDefault::__default_shadowSlopeBias);
                // 面光源阴影(EVSM)参数:老场景没有这几个 key,必须回落到默认值。
                // 不能用 at() —— 缺 key 会抛异常直接丢整盏灯;也不能用 0 —— 0 度的锥角会让阴影图退化成一个点
                d.shadowConeAngle = data.value("shadowConeAngle", __LightDataDefault::__default_areaShadowConeAngle);
                d.shadowEvsmExponent = data.value("shadowEvsmExponent", __LightDataDefault::__default_areaShadowEvsmExponent);
                d.shadowPenumbraScale = data.value("shadowPenumbraScale", __LightDataDefault::__default_areaShadowPenumbraScale);
                d.shadowNearPlaneScale = data.value("shadowNearPlaneScale", __LightDataDefault::__default_areaShadowNearPlaneScale);
                // 老场景没有这个 key:必须回落到 15,不能落 0 —— 0 会让 far 被 clamp 成 near*2,阴影几乎全丢
                d.areaShadowDistance = data.value("areaShadowDistance", __LightDataDefault::__default_areaShadowDistance);
                d.textureGUID = data.value("textureGUID", AssetGUID{});
                d.radius = data.value("radius", __LightDataDefault::__default_lightRadius);
                d.radiusUseDefault = data.value("radiusUseDefault", true);

                light = RenderLight(d);
                break;
            }

            default:
                return false;
            }

            light.renderCube = json.at("renderCube").get<bool>();
            return true;
        }));

    result.push_back(GenerateComponentCodec<DDGIVolumeComponent>(
        "engine.ddgi_volume",
        "DDGI Volume",
        // Encode
        [](const DDGIVolumeComponent& volume) -> Json {
            Json edits = Json::array();
            if (volume.edits)
            {
                for (const auto& [key, edit] : *volume.edits)
                {
                    if (!edit.disabled && !edit.locked)
                        continue;
                    const glm::ivec3 cell = DDGIUnpackCell(key);
                    edits.push_back({
                        { "cell", Json{ cell.x, cell.y, cell.z } },
                        { "offset", EncodeVec3(edit.offset) },
                        { "disabled", edit.disabled },
                        { "locked", edit.locked }
                    });
                }
            }
            return {
                { "enable", volume.visible },
                { "spacing", EncodeVec3(volume.spacing) },
                { "counts", Json{ volume.counts.x, volume.counts.y, volume.counts.z } },
                { "priority", volume.priority },
                { "fadeCells", volume.fadeCells },
                { "autoRelocate", volume.autoRelocate },
                { "edits", std::move(edits) }
            };
        },
        // Decode
        [](DDGIVolumeComponent& volume, const Json& json) -> bool {
            if (!json.is_object())
                return false;
            try
            {
                volume.visible = json.value("enable", true);
                if (json.contains("spacing") && !DecodeVec3(json["spacing"], volume.spacing))
                    return false;
                volume.spacing = glm::max(volume.spacing, glm::vec3(0.25f));
                if (json.contains("counts"))
                {
                    const auto& counts = json["counts"];
                    if (!counts.is_array() || counts.size() != 3)
                        return false;
                    volume.counts = glm::clamp(
                        glm::uvec3(counts[0].get<uint32_t>(), counts[1].get<uint32_t>(), counts[2].get<uint32_t>()),
                        glm::uvec3(1u), glm::uvec3(255u));
                }
                volume.priority = json.value("priority", 10);
                volume.fadeCells = std::max(0.01f, json.value("fadeCells", 1.0f));
                volume.autoRelocate = json.value("autoRelocate", true);

                auto edits = std::make_shared<DDGIProbeEditMap>();
                if (json.contains("edits") && json["edits"].is_array())
                {
                    for (const auto& record : json["edits"])
                    {
                        if (!record.is_object() || !record.contains("cell") || !record["cell"].is_array() || record["cell"].size() != 3)
                            continue;
                        const glm::ivec3 cell(record["cell"][0].get<int>(), record["cell"][1].get<int>(), record["cell"][2].get<int>());
                        DDGIProbeEdit edit;
                        if (record.contains("offset"))
                            DecodeVec3(record["offset"], edit.offset);
                        edit.disabled = record.value("disabled", false);
                        edit.locked = record.value("locked", false);
                        (*edits)[DDGIPackCell(cell)] = edit;
                    }
                }
                volume.edits = edits->empty() ? nullptr : std::shared_ptr<const DDGIProbeEditMap>(std::move(edits));
                return true;
            }
            catch (const Json::exception&)
            {
                return false;
            }
        }));

    result.push_back(GenerateComponentCodec<SkyBox>(
        "hy.engine.component.SkyBox",
        "SkyBox",
        // Encode
        [](const SkyBox& skybox) {
            return Json{
                { "hdr", skybox.environmentGuid },
                { "visible", skybox.visible },
                { "overlayTarget", static_cast<uint32_t>(skybox.overlayTarget) }
            };
        },
        // Decode
        [](SkyBox& skybox, const Json& data) -> bool {
            if (!data.is_object())
                return false;
            skybox.environmentGuid = data.value("hdr", std::string{});
            skybox.visible = data.value("visible", true);
            skybox.overlayTarget = RenderOverlayDef::SceneView;
            if (data.contains("overlayTarget"))
            {
                if (!data["overlayTarget"].is_number_unsigned())
                    return false;
                skybox.overlayTarget = data["overlayTarget"].get<uint32_t>();
            }
            skybox.cube.reset();		// 运行时缓存，由场景反序列化的环境 resolver 按 GUID 填入
            return true;
        },
        {}, {}, {}, 1,
        std::vector<ComponentProperty>{
            MakeComponentProperty<SkyBox, bool>("visible", "Visible", &SkyBox::visible, EditorPropertyKind::Boolean)
        }
    ));

    result.push_back(GenerateComponentCodec<EffectComponent>(
        "engine.particle_emitter", // Existing scene identifier.
        "Effect",
        [](const EffectComponent& component) {
            return Json{ {"enable", component.enable}, {"effectAsset", component.effectAsset},
                {"effect", NEffectCodec::Encode(component.effect)} };
        },
        [](EffectComponent& component, const Json& data) {
            if (!data.is_object() || (data.contains("enable") && !data["enable"].is_boolean())) return false;
            const auto key = data.contains("effectAsset") ? "effectAsset" : "emitterAsset";
            if (data.contains(key) && !data[key].is_string()) return false;
            if (!NEffectCodec::Decode(data.contains("effect") ? data.at("effect") : data, component.effect)) return false;
            component.enable = data.value("enable", true);
            component.effectAsset = data.value(key, std::string{});
            component.Restart();
            return true;
        },
        {}, {}, {}, 1,
        std::vector<ComponentProperty>{
            MakeComponentProperty<EffectComponent, bool>("enable", "Enable", &EffectComponent::enable, EditorPropertyKind::Boolean)
        }
    ));

    return result;
}
