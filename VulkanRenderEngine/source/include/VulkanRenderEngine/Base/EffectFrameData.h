#pragma once

#include "EffectMaterial.h"
#include <cstdint>
#include <cmath>
#include <span>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

class StaticModel;
class Material;

enum class EffectGeometry { Sprite, Cube, Sphere, Model, DynamicMesh };
enum class EffectBlendMode { Additive = 0, AlphaBlend = 1 };
enum class EffectFacing { CameraPlane = 0, CameraPosition, VelocityAligned, AxisLocked };
enum class EffectMask { None = 0, Disc, SoftDisc };

// Local-space triangle list. Indices are relative to this mesh, even after packing.
struct EffectVertex
{
	glm::vec3 position{ 0.0f };
	glm::vec2 uv{ 0.0f };
	glm::vec4 color{ 1.0f };
};

struct EffectMeshRange
{
	uint32_t firstIndex;
	uint32_t indexCount;
	int32_t vertexOffset;
	float radius;
};

// One stream per producer. The pass concatenates streams from different producers.
class EffectGeometryStream
{
public:
	uint32_t AddMesh(std::span<const EffectVertex> vertices, std::span<const uint32_t> indices)
	{
		if (vertices.empty() || indices.empty() || indices.size() % 3)
			throw std::invalid_argument("Expected a nonempty indexed triangle list");
		CheckCapacity(vertices.size(), indices.size());
		for (auto i : indices)
			if (i >= vertices.size())
				throw std::out_of_range("Effect index outside local vertex span");

		float radius = 0;
		for (const auto& v : vertices)
		{
			const float distance = glm::length(v.position);
			if (!std::isfinite(distance))
				throw std::invalid_argument("Invalid effect vertex position");
			radius = glm::max(radius, distance);
		}
		const auto id = static_cast<uint32_t>(_ranges.size());
		_ranges.push_back({ static_cast<uint32_t>(_indices.size()), static_cast<uint32_t>(indices.size()),
			static_cast<int32_t>(_vertices.size()), radius });
		_vertices.insert(_vertices.end(), vertices.begin(), vertices.end());
		_indices.insert(_indices.end(), indices.begin(), indices.end());
		return id;
	}

	uint32_t Append(const EffectGeometryStream& source)
	{
		if (this == &source)
			throw std::invalid_argument("Cannot append an effect stream to itself");
		CheckCapacity(source._vertices.size(), source._indices.size());
		const auto base = static_cast<uint32_t>(_ranges.size());
		for (auto range : source._ranges)
		{
			range.firstIndex += static_cast<uint32_t>(_indices.size());
			range.vertexOffset += static_cast<int32_t>(_vertices.size());
			_ranges.push_back(range);
		}
		_vertices.insert(_vertices.end(), source._vertices.begin(), source._vertices.end());
		_indices.insert(_indices.end(), source._indices.begin(), source._indices.end());
		return base;
	}

	const EffectMeshRange* Find(uint64_t id) const { return id < _ranges.size() ? &_ranges[id] : nullptr; }
	std::span<const EffectVertex> Vertices() const { return _vertices; }
	std::span<const uint32_t> Indices() const { return _indices; }
	void Clear() { _vertices.clear(); _indices.clear(); _ranges.clear(); }

private:
	void CheckCapacity(std::size_t vertices, std::size_t indices) const
	{
		if (vertices > INT32_MAX - _vertices.size() || indices > UINT32_MAX - _indices.size())
			throw std::length_error("Effect geometry exceeds indexed draw limits");
	}
	std::vector<EffectVertex> _vertices;
	std::vector<uint32_t> _indices;
	std::vector<EffectMeshRange> _ranges;
};

// Only draw state belongs in the key. Simulation and lifetime stay with the producer.
struct EffectDrawState
{
	EffectGeometry geometry = EffectGeometry::Sprite;
	EffectBlendMode blendMode = EffectBlendMode::Additive;
	EffectFacing facing = EffectFacing::CameraPlane;
	EffectMask mask = EffectMask::None;
	std::shared_ptr<Material> material;
	std::shared_ptr<StaticModel> model; // Model uses the materials of its submeshes.
	uint32_t dynamicMesh = UINT32_MAX; // Index in this producer's geometry stream.

	bool operator==(const EffectDrawState&) const = default;
};

struct EffectInstance
{
	glm::vec3 position{ 0.0f };
	float opacity = 1.0f;
	glm::quat rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
	glm::vec3 scale{ 1.0f };
	glm::vec3 color{ 1.0f };
	EffectMaterialSample effect;

	void SetMaterial(const EffectMaterialParams& params, float seconds, float normalizedAge, glm::vec3 tint)
	{
		effect = params.Evaluate(seconds, normalizedAge);
		color = tint * params.intensity;
	}
};

struct EffectDrawBatch
{
	EffectDrawState state;
	uint32_t firstInstance = 0;
	uint32_t instanceCount = 0;
	// EffectPass inflates the center bounds by maxExtent * geometry radius.
	glm::vec3 centerMin{ (std::numeric_limits<float>::max)() };
	glm::vec3 centerMax{ (std::numeric_limits<float>::lowest)() };
	float maxExtent = 0.0f;

	bool ValidFor(std::size_t size) const
	{
		return instanceCount && firstInstance < size && instanceCount <= size - firstInstance;
	}
};

// Publish as shared_ptr<const EffectFrameData> after all writers finish.
struct EffectFrameData
{
	EffectGeometryStream geometry;
	std::vector<EffectInstance> instances;
	std::vector<EffectDrawBatch> batches;

	// Parallel producers use disjoint preallocated ranges and private batch lists.
	static void Record(std::vector<EffectDrawBatch>& draws, uint32_t index, const EffectDrawState& state, const EffectInstance& instance)
	{
		if (draws.empty() || uint64_t(draws.back().firstInstance) + draws.back().instanceCount != index
			|| draws.back().state != state)
			draws.push_back(EffectDrawBatch{ state, index });

		auto& batch = draws.back();
		const auto scale = glm::abs(instance.scale);
		const float xy = glm::max(scale.x, scale.y);
		const float extent = state.geometry == EffectGeometry::Sprite ? xy : glm::max(xy, scale.z);
		batch.centerMin = glm::min(batch.centerMin, instance.position);
		batch.centerMax = glm::max(batch.centerMax, instance.position);
		batch.maxExtent = glm::max(batch.maxExtent, extent);
		++batch.instanceCount;
	}

	void Submit(const EffectDrawState& state, const EffectInstance& instance)
	{
		if (state.geometry == EffectGeometry::DynamicMesh && !geometry.Find(state.dynamicMesh))
			throw std::out_of_range("Unknown dynamic effect mesh");
		if (instances.size() >= UINT32_MAX)
			throw std::length_error("Effect frame exceeds 32-bit instance indexing");
		const auto index = static_cast<uint32_t>(instances.size());
		Record(batches, index, state, instance);
		instances.push_back(instance);
	}
};
