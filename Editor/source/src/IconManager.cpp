#include "IconManager.h"
#include <filesystem>
#include "VulkanRenderEngine/VKContext.h"

IconManager* IconManager::Get() {
	static IconManager* instance = new IconManager();
	return instance;
}

IconManager::IconManager() {}

void IconManager::Need() const
{
	static std::once_flag flag;
	std::call_once(flag, [&] {
		LoadIcons();
		});
}

void IconManager::LoadIcons() const
{
	auto cmd = VKCONTEXT->GetCommandBuffer();

	auto LoadTex = [&](const std::string& path)->Icon {
		auto tex = std::make_shared<Texture2D>(path);
		if (!tex->IsEmpty())
			tex->TransitionLayout(cmd, nullptr, ImageLayout::BindStage::Graphics, ImageLayout::BindUsage::Read);
		return Icon{ .tex = tex };
		};

	m_icons["folder"] = LoadTex("Icons/folder.png");
	m_icons["file"] = LoadTex("Icons/file.png");
	m_icons["model"] = LoadTex("Icons/mesh.png");
	m_icons["texture"] = LoadTex("Icons/texture.png");
	m_icons["material"] = LoadTex("Icons/material.png");
	m_icons["scene"] = LoadTex("Icons/scene.png");
	m_icons["audio"] = LoadTex("Icons/audio.png");
	m_icons["script"] = LoadTex("Icons/luascript.png");
	m_icons["uidocument"] = LoadTex("Icons/uiscript.png");
	m_icons["uistyle"] = LoadTex("Icons/uistyle.png");
	m_icons["uistyle"] = LoadTex("Icons/uistyle.png");
	m_icons["animationgraph"] = LoadTex("Icons/animationgraph.png");
	m_icons["hdri"] = LoadTex("Icons/hdri.png");
	m_icons["skeleton"] = LoadTex("Icons/skeleton.png");
	m_icons["animationclip"] = LoadTex("Icons/animationclip.png");
	m_icons["particleemitter"] = LoadTex("Icons/particleemitter.png");

	if (cmd->IsRecording())
		cmd->SubmitNowAndWait();
}

ImTextureID IconManager::GetIcon(const std::string& name) const
{
	Need();

	auto it = m_icons.find(name);
	if (it == m_icons.end())
		return ImTextureID(0);

	auto& icon = it->second;
	if (icon.descSet == VK_NULL_HANDLE && icon.tex && !icon.tex->IsEmpty())
	{
		LockGuard guard_pool(VKCONTEXT->GetDescriptorPoolRequestMutex());
		icon.descSet = ImGui_ImplVulkan_AddTexture(
			icon.tex->GetImageView(vk::ImageAspectFlagBits::eColor),
			VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
		);
	}

	return ImTextureID(icon.descSet);
}

ImTextureID IconManager::GetIconByAssetType(AssetType type) const
{
	Need();

	if (type == AssetType::StaticMesh || type == AssetType::StaticModel ||
		type == AssetType::SkinnedMesh || type == AssetType::SkinnedModel) {
		return GetIcon("model");
	}
	else if (type == AssetType::Texture || type == AssetType::Sprite || type == AssetType::AnimatedImage) {
		return GetIcon("texture");
	}
	else if (type == AssetType::Material) {
		return GetIcon("material");
	}
	else if (type == AssetType::Scene) {
		return GetIcon("scene");
	}
	else if (type == AssetType::Audio) {
		return GetIcon("audio");
	}
	else if (type == AssetType::HdrEnvironment) {
		return GetIcon("hdri");
	}
	else if (type == AssetType::Script) {
		return GetIcon("script");
	}
	else if (type == AssetType::UiDocument) {
		return GetIcon("uidocument");
	}
	else if (type == AssetType::UiStyle) {
		return GetIcon("uistyle");
	}
	else if (type == AssetType::AnimationGraph) {
		return GetIcon("animationgraph");
	}
	else if (type == AssetType::Skeleton) {
		return GetIcon("skeleton");
	}
	else if (type == AssetType::AnimationClip) {
		return GetIcon("animationclip");
	}
	else if (type == AssetType::ParticleEmitter) {
		return GetIcon("particleemitter");
	}

	return GetIcon("file");
}

ImTextureID IconManager::GetIconByFilePath(const std::string& filePath) const
{
	Need();

	std::string ext = std::filesystem::path(filePath).extension().string();
	std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);

	if (ext == ".fbx" || ext == ".obj" || ext == ".gltf" || ext == ".stl") {
		return GetIcon("model");
	}
	else if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" || ext == ".gif") {
		return GetIcon("texture");
	}
	else if (ext == ".hdr") {
		return GetIcon("scene");
	}
	else if (ext == ".mat") {
		return GetIcon("material");
	}
	else if (ext == ".scene") {
		return GetIcon("scene");
	}
	else if (ext == ".mp3" || ext == ".wav") {
		return GetIcon("audio");
	}
	else if (ext == ".lua" || ext == ".ui" || ext == ".uistyle") {
		return GetIcon("file");
	}
	return GetIcon("file");
}

void IconManager::Release()
{
	{
		LockGuard guard_pool(VKCONTEXT->GetDescriptorPoolRequestMutex());
		for (auto& [name, icon] : m_icons)
		{
			if (icon.descSet != VK_NULL_HANDLE)
				ImGui_ImplVulkan_RemoveTexture(icon.descSet);
			icon.descSet = VK_NULL_HANDLE;
		}
	}
	m_icons.clear();
}

ImTextureID IconManager::GetFolderIcon() const
{
	Need();

	return GetIcon("folder");
}