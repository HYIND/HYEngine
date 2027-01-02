#pragma once

#include "AssetLoader.h"
#include "CommonData/AssetGUIDDef.h"
#include <vector>

class AssetObject;
class AssetStroage;
struct AssetLoadSessionState;

// A batch owns temporary source results only. Submitted tasks retain them until
// their work ends. Finish closes admission without waiting for or cancelling IO.
class HY_ENGINE_API AssetLoadSession
{
public:
	using AssetRequest = std::shared_ptr<AssetLoadTask<std::shared_ptr<AssetObject>>>;

	AssetLoadSession(AssetLoadSession&&) noexcept = default;
	AssetLoadSession& operator=(AssetLoadSession&&) noexcept = default;
	std::shared_ptr<AssetObject> LoadAsset(const AssetGUID& guid) const;
	AssetRequest RequestAsset(const AssetGUID& guid, AssetLoadPriority priority = AssetLoadPriority::Normal) const;
	std::vector<AssetRequest> RequestAssets(const std::vector<AssetGUID>& guids, AssetLoadPriority priority = AssetLoadPriority::Normal) const;
	size_t GetAnimationParseCount() const;
	// Like destruction, call after all submitting threads have returned.
	void Finish() { _state.reset(); }

private:
	friend class AssetStroage;
	friend class ScopedAssetLoadSession;
	explicit AssetLoadSession(std::shared_ptr<AssetLoadSessionState> state) : _state(std::move(state)) {}
	std::shared_ptr<AssetLoadSessionState> _state;
};

// Bind existing LoadAsset calls on this thread to a batch, including host
// callbacks from modules. Nested scopes restore the previous binding.
class HY_ENGINE_API ScopedAssetLoadSession
{
public:
	explicit ScopedAssetLoadSession(AssetLoadSession session);
	~ScopedAssetLoadSession();
	ScopedAssetLoadSession(const ScopedAssetLoadSession&) = delete;
	ScopedAssetLoadSession& operator=(const ScopedAssetLoadSession&) = delete;

private:
	std::shared_ptr<AssetLoadSessionState> _previous;
};
