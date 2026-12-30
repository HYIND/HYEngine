#pragma once

#include "Project/AssetMeta.h"

class ProjectManager;

// AnimationGraph 资产的可视化状态机编辑器窗口：
//   左栏：Parameters 参数表（Float / Bool / Int / Trigger）
//   中栏：节点画布（拖拽状态节点、贝塞尔迁移连线、创建/删除状态与迁移、平移画布）
//   右栏：选中状态或迁移边的属性面板（含拖入 AnimationClip 绑定）
//   底栏：Save / Restore / 未保存标记
namespace AnimationGraphEditor
{
	void Open(const AssetGUID& guid);
	void Draw(ProjectManager* projectManager);
}
