#pragma once

#include "Project/AssetMeta.h"

class ProjectManager;

// 粒子发射器资产的编辑窗口：左边实时预览（真实 CPU 模拟 + GPU 渲染），右边参数面板
// 直接复用组件属性面板里已经写好的那套 Generator/Updater UI（PropertiesHelper::DrawComponent<ParticleEmitter>），
// 不维护第二份一样的 UI 代码。交互模型和材质编辑器（ImguiLayoutMaterialEditor.cpp）一致：
// 打开后编辑的是运行时资产对象的当前状态（含未保存的修改），Save 落盘，Restore 还原到打开时的样子。
namespace ParticleEmitterEditor
{
	void Open(const AssetGUID& guid);
	void Draw(ProjectManager* projectManager);
}
