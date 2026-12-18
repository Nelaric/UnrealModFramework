<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](ModAuthor.md) | 简体中文

# 制作第一个 Mod

[文档首页](../README.zh-CN.md) · [SDK 指南](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md) · [故障排查](../Troubleshooting.zh-CN.md) · [常见问题](../FAQ.zh-CN.md)

**ScoreEcho** 在分数变化后记录新分数。本例仅用 C++20 编译成 WASM，无需 Cook 资产或从源码构建游戏。

```mermaid
flowchart LR
  SDK[游戏 SDK] --> Code[ScoreEchoBehavior.h] --> Build[打包Mod]
  Build --> File[ScoreEcho-1.0.0.mod] --> Game[游戏日志]
```

## 1. 获取配套 SDK

向游戏团队索取 Windows x64 作者 SDK、准确的 UE Editor 构建信息和打开日志的配套开发版游戏。本例依赖[计分板接入教程](GameDeveloper.zh-CN.md)中的能力。在提供 `DevelopmentEditor` 的插件中查找 `Native/Include/SDK/Public/ScoreBoard.h`、同目录的 `GameNativeSDK.h` 和 `Resources/Toolchains/Wasm/`，确认已发布 `UScoreBoardModBehavior`、`Hook_PostChangeScore` 和 `GetScore()`。

这些名称是教程约定。换用其他游戏时，父类、回调、API 和触发条件都要以该游戏提供的内容为准。UMF 发行包提供框架，游戏团队单独分发 SDK。

## 2. 创建空工程

1. 安装平台、架构和 BuildId 均匹配的指定编辑器。在**游戏 → 空白**中新建名为 `ScoreEcho` 的**蓝图**工程，不添加初学者内容。WASM 编译器由 SDK 提供。关闭编辑器。
2. 将完整 SDK 插件复制进 `ScoreEcho/Plugins/`。若 SDK 包含多个插件，一并复制其 `Plugins/` 下的所有插件。在**编辑 → 插件**启用所提供的插件，按提示重启。在关卡编辑器工具栏找到 **打包Mod**。
3. 本例的 `Content/` 下不要保存地图或资产。手动创建下列源码目录，SDK 会直接收集这些文件。这个头文件无需游戏模块或 `.Build.cs`。

~~~text
ScoreEcho/
  ScoreEcho.uproject
  Plugins/<SDK plugin>/
  Content/
  Source/ScoreEcho/Public/ScoreEchoBehavior.h
~~~

## 3. 编写行为

将以下内容保存到 `Source/ScoreEcho/Public/ScoreEchoBehavior.h`。生成头文件放在最后包含，打包器会生成它并从覆写推断订阅。

~~~cpp
#pragma once
#include "ScoreBoard.h"
#include "ScoreEchoBehavior.generated.h"

UCLASS()
class UScoreEchoBehavior : public UScoreBoardModBehavior
{
    GENERATED_BODY()

public:
    void Hook_PostChangeScore() override
    {
        UE_LOG(LogTemp, Log, TEXT("ScoreEcho score=%d"), GetScore());
    }
};
~~~

回调在操作成功后执行。`GetScore()` 使用触发回调的 Actor。本例无需显式注册、查找对象或编写 `Extensions.json`。

## 4. 打包并安装

1. 点击 **打包Mod**。没有资产时跳过平台选择。首次成功打包且输出目录为空时，预期得到 `Saved/PackagedMods/ScoreEcho-1.0.0.mod`。请跨版本保留 `Config/DefaultGame.ini` 中的 `[Mod] Guid`。
2. 失败时查看 `Saved/ModPackaging/<任务>/Result.json` 及 `Editor.log`。若提示 Cook，请检查模板内容或已保存关卡。含资产的包需要游戏方批准其摘要。
3. 关闭游戏，按发行方的说明安装。默认 Windows 打包游戏将文件直接放到实际游戏可执行文件旁的 `Mods/` 中。教程的 PIE 宿主使用 `<游戏>/Binaries/Win64/Mods/`。本例只保留一个版本。
4. 启动匹配的游戏并进入计分板关卡。该 Actor 开局加十分。在游戏日志或 PIE 输出日志中查找 `ScoreEcho score=10`。若未出现，先查看 `LogModLoader` 的加载结果，再排查回调。

接下来可在 [SDK 指南](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md)学习蓝图实现、内容、依赖及分发。分享包前请查阅[兼容性](../Compatibility.zh-CN.md)。
