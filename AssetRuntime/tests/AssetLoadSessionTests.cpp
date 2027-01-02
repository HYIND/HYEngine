#include "Project/ProjectManager.h"
#include "Project/AssetObject.h"
#include "VulkanRenderEngine/Base/AnimationClip.h"
#include <filesystem>
#include <chrono>
#include <iostream>
#include <stdexcept>

// Run from the repository root against the demo project with the Release engine.
int main()
{
    using Clock = std::chrono::steady_clock;
    auto root = std::filesystem::absolute("bin/temp/project2");
    ProjectManager project;
    if (!project.OpenProject((root / "TestFPSDemo.project").string()))
        return 1;
    const auto projectFile = (root / "TestFPSDemo.project").string();
    std::vector<AssetGUID> ids;
    for (int i = 1; i <= 17; ++i)
    {
        auto meta = project.GetDatabase()->GetAssetMetaByPath("Asset\\Enemy\\Lockdown\\Model\\AnimationClip_" +
                                                              std::to_string(i) + "_LD09_Skinned.fbx.meta");
        if (!meta)
            return 2;
        ids.push_back(meta->guid);
    }
    // Mix async and blocking requests for the same source and GUID.
    auto t = Clock::now();
    auto batch = project.BeginLoadSession();
    auto requests = batch.RequestAssets(ids);
    auto duplicate = batch.LoadAsset(ids.front());
    if (!duplicate || duplicate != requests.front()->WaitResult())
        return 3;
    std::vector<std::shared_ptr<AnimationClip>> clips;
    for (auto &task : requests)
    {
        auto asset = task->WaitResult();
        if (!asset || !asset->AsAnimationClip())
            return 6;
        clips.push_back(asset->AsAnimationClip());
    }
    if (batch.GetAnimationParseCount() != 1 || batch.LoadAsset("missing"))
        return 7;
    std::cout << "17 clips, one parse, " << std::chrono::duration<double, std::milli>(Clock::now() - t).count()
              << " ms\n";
    batch.Finish();
    if (batch.LoadAsset(ids.front()) || batch.RequestAsset(ids.front())->WaitResult())
        return 8;
    if (project.LoadAsset(ids.front()) != duplicate)
        return 9;
    auto stale = project.BeginLoadSession();
    project.CloseProject();
    if (!project.OpenProject(projectFile) || stale.LoadAsset(ids.front()))
        return 10;
    // Reopen to force the original single-clip import path for comparison.
    auto start = Clock::now();
    size_t keys = 0;
    auto same = [&](const auto &a, const auto &b, auto value) {
        if (a.size() != b.size())
            return false;
        for (size_t k = 0; k < a.size(); ++k)
        {
            if (a[k].timeStamp != b[k].timeStamp || value(a[k]) != value(b[k]))
                return false;
            ++keys;
        }
        return true;
    };
    for (int i = 0; i < 17; i++)
    {
        auto original = project.LoadAsset(ids[i]);
        if (!original)
            return 11;
        auto orig = original->AsAnimationClip();
        auto c = clips[i];
        if (!orig || !c || orig->GetName() != c->GetName() ||
            orig->GetSkeletonNodeCount() != c->GetSkeletonNodeCount() ||
            orig->GetDuration() != c->GetDuration() || orig->GetTicksPerSecond() != c->GetTicksPerSecond() ||
            orig->GetChannels().size() != c->GetChannels().size())
            return 4;
        for (size_t j = 0; j < c->GetChannels().size(); ++j)
        {
            auto &a = orig->GetChannels()[j];
            auto &b = c->GetChannels()[j];
            if (a.nodeIndex != b.nodeIndex ||
                !same(a.positions, b.positions, [](auto &k) { return k.position; }) ||
                !same(a.rotations, b.rotations, [](auto &k) { return k.orientation; }) ||
                !same(a.scales, b.scales, [](auto &k) { return k.scale; }))
                return 5;
        }
    }
    std::cout << "single loads + compare "
              << std::chrono::duration<double, std::milli>(Clock::now() - start).count() << " ms, exact keys "
              << keys << std::endl;

    if (stale.LoadAsset(ids.front()))
        return 12;
    project.CloseProject();
    if (!project.OpenProject(projectFile))
        return 13;
    auto serial = project.BeginLoadSession();
    for (auto &id : ids)
        if (!serial.LoadAsset(id))
            return 14;
    if (serial.GetAnimationParseCount() != 1)
        return 15;
    std::weak_ptr<AnimationClip> retained = serial.LoadAsset(ids[0])->AsAnimationClip();
    project.CloseProject();
    if (retained.expired())
        return 22;
    serial.Finish();
    if (!retained.expired())
        return 23;
    if (!project.OpenProject(projectFile))
        return 16;
    auto pending = project.BeginLoadSession();
    auto jobs = pending.RequestAssets(ids);
    pending.Finish();
    for (auto &job : jobs)
        if (!job->WaitResult())
            return 17;
    project.CloseProject();
    if (!project.OpenProject(projectFile))
        return 18;
    {
        ScopedAssetLoadSession outer(project.BeginLoadSession());
        if (!project.LoadAsset(ids[0]))
            return 19;
        {
            ScopedAssetLoadSession inner(project.BeginLoadSession());
            if (!project.RequestAsset(ids[1])->WaitResult())
                return 20;
        }
        if (!project.LoadAsset(ids[2]))
            return 21;
    }
    // Failed jobs must not poison the GUID cache. Inject a provider exception,
    // then a missing FBX, then restore the real path without changing the GUID.
    struct Paths final : IAssetFullPathProvider
    {
        std::filesystem::path root;
        int attempt = 0;
        std::string GetFullPath(const AssetPath &path) override
        {
            if (std::filesystem::path(path).extension() == ".fbx")
            {
                if (++attempt == 1)
                    throw std::runtime_error("intentional path failure");
                if (attempt == 2)
                    return (root / "missing-file.fbx").string();
            }
            return (root / path).string();
        }
    };
    auto paths = std::make_shared<Paths>();
    paths->root = root;
    auto storage = std::make_shared<AssetStroage>();
    storage->SetMetadataProvider(project.GetDatabase());
    storage->SetPathProvider(paths);
    auto retry = storage->BeginLoadSession();
    if (retry.LoadAsset(ids[0]) || retry.LoadAsset(ids[0]) || !retry.LoadAsset(ids[0]))
        return 24;
    if (paths->attempt != 3 || retry.GetAnimationParseCount() != 1)
        return 25;
    std::cout << "session checks passed\n";
}
