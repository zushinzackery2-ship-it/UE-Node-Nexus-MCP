<div align="center">

<img src="assets/branding/nexus-512.png" width="112" height="112" alt="UE Node Nexus MCP">

# UE Node Nexus MCP

**面向 Unreal Engine 的类型化 MCP 桥接与本地 `.nexus` 文本资产工作流**

*本地文本镜像 · 多工作区语义合并 · 共享编辑器生命周期 · 编辑器内编译与回读*

![Unreal Engine](https://img.shields.io/badge/Unreal_Engine-5.8-313131?style=flat-square)
![Python](https://img.shields.io/badge/Python-3.11%2B-3776AB?style=flat-square)
![Platform](https://img.shields.io/badge/Platform-Windows_x64-0078D4?style=flat-square)
![License](https://img.shields.io/badge/License-MIT-2E8B57?style=flat-square)

</div>

---

> [!NOTE]
> **运行环境与边界**  
> 当前已验证平台为 Windows x64、Unreal Engine 5.8 与 Python 3.11+。MCP 服务与编辑器通过本机命名管道通信，原生插件需要与目标引擎版本匹配构建。

当前发行版为 [v0.7.0-ue5.8](https://github.com/zushinzackery2-ship-it/UE-Node-Nexus-MCP/releases/tag/v0.7.0-ue5.8)，包含配套 Python Wheel、UE 5.8.4 插件与 Agent Skill；更新内容见 [发行说明](release/v0.7.0.md)。

## 为什么引入本地文本层

材质、蓝图、Niagara 等 Unreal 资产往往包含成百上千个节点与引脚。逐节点通过 MCP 读写会让大段 JSON 反复涌入模型上下文，单次改动也可能拆成几十次工具调用。

UE Node Nexus MCP 在编辑器与模型之间加入了一层本地解码与协作层：编辑器负责导出真实资产结构，Python 服务将其转换为紧凑的 `.nexus` 文本并在本地完成校验、差异计划与三方合并；AI 像改代码一样直接编辑文本文件，提交后由编辑器统一应用差异、编译并回读结果。常规的资产管理、关卡编辑、视口诊断与实例控制则通过类型化 MCP 操作完成。

```text
MCP Client
  │  stdio (7 thin tools)
  ▼
Python MCP Service (.nexus 编解码 / 校验 / 本地版本库 / 编辑器生命周期管理)
  │  Windows Named Pipe
  ▼
Unreal Editor (UeNodeNexusGuard + UeNodeNexusBridge + UeNodeNexusVfxBridge)
```

---

## 功能概览

| 功能 | 说明 |
|:-----|:-----|
| **文本资产镜像** | Material、MaterialFunction、MaterialInstance、Blueprint、Niagara System 与属性型资产的导出、校验、差异计划与批量提交 |
| **HLSL 材质节点生成** | 将受支持的 HLSL 转为可编辑的 MaterialFunction 原生节点，提供多输出、稳定节点身份、布局保留与手改冲突诊断 |
| **场景镜像** | 当前世界已加载 Actor、蓝图 Actor、ISM/HISM 的稳定身份导出、文本编辑与批量实例操作 |
| **多 Agent 协作** | 独立工作区（checkout / commit / push）、本地版本历史（branch / tag / diff / revert / stash / rebase）、三方语义合并与失败恢复 |
| **统一 Schema 目录** | 基于当前 UE、插件与工程反射生成的参数与函数目录，校验器与模型共用同一份定义 |
| **共享编辑器管理** | 跨工作区复用同一 `.uproject` 的编辑器实例，提供启动仲裁、阻塞对话框观测、租约回收与安全退出保护 |
| **资产与关卡操作** | 资产索引、依赖与引用查询、创建/复制/移动/删除与 redirector 修复；Actor、组件、材质槽、Landscape、视口相机与截图 |
| **地形与关卡快照** | 按编辑层和顶点区域读写 Landscape 高度；从磁盘已保存版本导出 full / overlay 关卡快照与依赖回执 |
| **Movie Render Queue** | 管理已有序列的渲染队列、任务与镜头，配置原生输出/质量设置和已有 Graph 预设，启动、取消并查询进度与成片文件 |
| **VFX 支持** | Niagara 发射器、模块栈、Simulation Stage / Event Handler、DynamicInput 表达式、渲染器与用户参数编辑，Cascade 系统摘要（由可选插件提供） |
| **编译与诊断** | Blueprint / AnimBlueprint / 材质编译诊断、PIE / 脚本 / RHI 结构化错误采集、主视口像素与 GPU 探针及独立隔离验证 |

---

## 核心 API

MCP 服务对外暴露 7 个薄门面工具，内部操作通过注册表按需发现与调用：

| 分类 | API | 说明 |
|:-----|:----|:-----|
| **发现与校验** | `ue_context_get()` | 查看当前项目绑定、已启用能力组与可用编辑器实例 |
| **发现与校验** | `ue_capability_get()` | 查询操作索引、请求 schema 或 payload 示例 |
| **发现与校验** | `ue_plan_validate()` | 在执行前校验单条或批量操作的参数与执行计划 |
| **读取与追踪** | `ue_read()` | 读取资产、图、关卡、Niagara 与诊断信息；48 KiB 内直接返回数据，大结果提供 artifact 分页 |
| **读取与追踪** | `ue_diff_get()` | 按 diff token 分页读取操作前后的状态变化 |
| **执行** | `ue_execute()` | 执行类型化操作；批处理支持最多100步和前序结果引用，后台任务提供跨进程持久回执 |
| **文本协作** | `ue_sync()` | 管理 `.nexus` 工作区、schema、本地历史与恢复；`apply` 一步发布，`hlsl` 生成材质函数节点 |

### 基本工作流

```text
# 1. 连接或按需启动项目编辑器
ue_context_get(include_counts=true)
ue_execute("bridge_instance_ensure", {"mode": "reuse_or_start", "dry_run": false})

# 2. 检出文本工作区，直接编辑返回的 .nexus 文件后校验并发布
ue_sync("checkout", paths=["/Game/Materials"], options={"agent_id": "A", "dry_run": false})
ue_sync("lint", options={"workspace_id": "<id>"})
ue_sync("apply", paths=["/Game/Materials"], options={"workspace_id": "<id>", "message": "Adjust material"})

# 3. 任务结束释放会话租约
ue_execute("bridge_instance_release", {})
```

各子系统的详细契约与用法可直接查阅内置指南（也可通过 `workflow_guide_get` 在客户端内查询）：

| 主题 | 文档 |
|:-----|:-----|
| **快速上手与操作发现** | [getting_started.md](src/ue_node_nexus_mcp/guides/getting_started.md) |
| **协作入门与场景示例** | [collaboration_quickstart.md](src/ue_node_nexus_mcp/guides/collaboration_quickstart.md) |
| **完整协作、合并与恢复协议** | [collaboration.md](src/ue_node_nexus_mcp/guides/collaboration.md) |
| **共享编辑器与生命周期管理** | [instances.md](src/ue_node_nexus_mcp/guides/instances.md) |
| **编译、PIE 与隔离验证诊断** | [diagnostics_repair.md](src/ue_node_nexus_mcp/guides/diagnostics_repair.md) |
| **主视口探针与截图契约** | [viewport_diagnostics.md](src/ue_node_nexus_mcp/guides/viewport_diagnostics.md) |
| **HLSL 转材质函数节点** | [hlsl_nodes.md](src/ue_node_nexus_mcp/guides/hlsl_nodes.md) |
| **Movie Render Queue** | [movie_render.md](src/ue_node_nexus_mcp/guides/movie_render.md) |
| **本地镜像与存储清理** | [storage.md](src/ue_node_nexus_mcp/guides/storage.md) |

---

## 构建与安装

前置要求：Windows x64、Visual Studio 2022（C++ 游戏开发工作负载与 Windows SDK）、Unreal Engine 5.8、Python 3.11+。

### 1. 安装 Python 服务

从源码安装（使用发行包 Wheel 安装流程见 [release/INSTALL.md](release/INSTALL.md)）：

```bat
git clone https://github.com/zushinzackery2-ship-it/UE-Node-Nexus-MCP.git
cd UE-Node-Nexus-MCP
py -3 -m venv .venv
.venv\Scripts\python.exe -m pip install .
```

### 2. 编译并安装 UE 插件

将 `UE_NEXUS_ENGINE_DIR` 指向本机 UE 5.8 安装目录并构建插件：

```bat
set "UE_NEXUS_ENGINE_DIR=D:\Unreal\UE_5.8"
tests\compile_check\build_plugins.bat
```

关闭使用该引擎的编辑器后，将通过源码指纹与模块身份校验的插件安装到 `Engine/Plugins/Marketplace/`：

```bat
.venv\Scripts\python.exe -m tests.compile_check.install_engine --host build/validation --engine-dir "%UE_NEXUS_ENGINE_DIR%"
```

`UeNodeNexusBridge` 包含启动门禁（Guard）、核心桥接与视口诊断，为必需插件；`UeNodeNexusVfxBridge` 用于 Niagara 与 Cascade，按需启用。

### 3. 配置 MCP 客户端

将路径替换为实际安装位置与目标 `.uproject`，添加到客户端 MCP 配置（多个工作区指向同一 `.uproject` 时自动共享编辑器）：

```json
{
  "mcpServers": {
    "ue-node-nexus": {
      "command": "D:/Tools/UE-Node-Nexus-MCP/.venv/Scripts/ue-node-nexus-mcp.exe",
      "args": ["--response-mode", "minimal", "--project", "D:/UEProjects/MyProject/MyProject.uproject"],
      "env": {
        "UE_NEXUS_TIMEOUT_SECONDS": "30"
      }
    }
  }
}
```

可按需将仓库附带的 [Agent Skill](skill/ue-node-nexus-mcp/SKILL.md) 放入客户端技能目录。

---

## 常用配置

| 环境变量 | 默认值 | 说明 |
|:-----|:-----|:-----|
| **`UE_NEXUS_PROJECT_PATH`** | 无 | 目标 `.uproject` 路径，等同于 `--project` |
| **`UE_NEXUS_TRANSCODE_DIR`** | `<Project>/Saved/Nexus/Content_Transcoded` | 共享 `.nexus` 镜像与本地版本库根目录 |
| **`UE_NEXUS_RUNTIME_DIR`** | `%LOCALAPPDATA%/UE-Node-Nexus-MCP/Runtime` | 用户级实例管理状态目录 |
| **`UE_NEXUS_LOG_DIR`** | `%LOCALAPPDATA%/UE-Node-Nexus-MCP/Logs` | Python 阶段日志与轮转目录 |
| **`UE_NEXUS_VALIDATION_DIR`** | 工程同卷兄弟验证目录 | 隔离验证副本输出目录 |
| **`UE_NEXUS_TIMEOUT_SECONDS`** | `30` | 单次桥接请求超时（秒） |
| **`UE_NEXUS_RESPONSE_MODE`** | `minimal` | 默认响应模式：`minimal` 或 `full` |
| **`UE_NEXUS_FEATURES`** | 全部能力组 | 显式启用的能力组列表，逗号分隔 |
| **`UE_NEXUS_ENABLE_FEATURES`** | 空 | 追加启用的能力组 |
| **`UE_NEXUS_DISABLE_FEATURES`** | 空 | 禁用的能力组 |
| **`UE_NEXUS_VFX_SUPPORT`** | 自动探测 | 强制启用或关闭 VFX 能力（`true` / `false`） |

---

## 目录结构

```
UE-Node-Nexus-MCP/
├── Plugins/
│   ├── UeNodeNexusBridge/      # Guard 启动门禁、核心桥接与视口诊断
│   └── UeNodeNexusVfxBridge/   # 可选 Niagara / Cascade 桥接
├── src/ue_node_nexus_mcp/      # MCP 门面、实例管理、诊断、隔离与 .nexus 协作
├── tests/                      # 单元、契约、编译、压力与实机验证套件
├── skill/ue-node-nexus-mcp/    # 随附 Agent Skill 与操作参考
├── release/                    # 发行包构建、校验与安装/开发文档
├── assets/branding/            # 项目图标资源
├── pyproject.toml
└── LICENSE
```

完整的模块清单、测试命令与发布校验流程见 [开发指南](release/DEVELOPMENT.md)。

---

## 支持边界

| 项目 | 当前范围 |
|:-----|:-----|
| **引擎版本** | 已针对 Unreal Engine 5.8 验证；其他版本需重新编译并核验引擎 API |
| **场景范围** | 覆盖当前世界已加载对象（含隐藏子关卡）；Level Instance / Packed Level Actor、Foliage / PCG 需专用扩展 |
| **构造脚本** | Construction Script 生成的组件与实例数组按只读边界导出，常规可编辑组件覆盖正常应用 |
| **Blueprint** | `ParentClass` 仅在新建时指定；继承组件属性、宏、委托与接口存在只读边界 |
| **Niagara** | 支持发射器、模块栈、Simulation Stage / Event Handler 与基于脚本资产的 `@dynamic` 表达式；独立 Emitter 资产、Scratch Pad 与自定义 HLSL 按只读保留 |
| **HLSL 节点生成** | 目标为 MaterialFunction；受支持语法与数值/采样语义见专用指南，不支持的构造返回源码位置诊断 |
| **Movie Render Queue** | 渲染已有 Level Sequence，使用本地 PIE 执行器及传统设置或已有 Graph 预设；Sequencer 轨道创作与 Graph 节点编辑另行扩展 |
| **不透明节点** | `@opaque` 节点支持保留、移动、删除与连线，内部专有数据保持原样 |
| **批次粒度** | 每个资产使用独立编辑器事务；多资产批量提交按返回诊断与状态逐项确认 |
| **版本库范围** | 支持同机多 MCP 进程共享本地版本库；远程推送与 Git CLI 互操作另行规划 |

源码按 [MIT License](LICENSE) 许可发布；Unreal Engine 及其工具链遵循 Epic Games 的许可条款。

---

<div align="center">

**Platform:** Windows x64 | **Unreal Engine:** 5.8 | **License:** MIT

</div>
