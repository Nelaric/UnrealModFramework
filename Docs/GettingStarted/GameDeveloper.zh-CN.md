<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](GameDeveloper.md) | 简体中文

# 为游戏开放第一个 Mod Hook

[文档首页](../README.zh-CN.md) · [游戏开发者指南](../GameDeveloperGuide.zh-CN.md) · [故障排查](../Troubleshooting.zh-CN.md) · [常见问题](../FAQ.zh-CN.md)

**目标**是在单机游戏里放置计分板。游戏修改分数后，Mod 记录新分数。计分板和 Mod 都由两篇教程带你创建，仓库不附带这些资产。

```mermaid
flowchart LR
  A[游戏 Actor] --> B[Development Editor] --> C[作者 SDK]
  C --> D[ScoreEcho-1.0.0.mod] --> E[Standalone PIE]
```

## 1. 准备游戏工程

在 Windows x64 开发机上安装 UE 5.6.1、配套 MSVC C++ 工具链和 Windows SDK。使用能正常运行的 UE **游戏 → 空白 → C++** 工程，例如 `ScoreGame`，也可使用已有 C++ 模块。保存一个可玩的关卡，关闭编辑器，保留工程原有设置。本路线使用 Windows PIE 的 **Standalone** 网络模式、核心插件和纯 WASM。

## 2. 安装插件

1. 若[发行页](https://github.com/Nelaric/UnrealModFramework/releases)提供 `Windows-x86_64` 压缩包，配合相同标签下的文档使用。从仓库接入时，在同一修订[构建 ModTool 并导出开发插件](../GameDeveloperGuide.zh-CN.md#安装-modframework)。保持发行目录完整。
2. 将 `ModFramework/` 复制到 `ScoreGame/Plugins/`，确认描述文件位于 `Plugins/ModFramework/ModFramework.uplugin`。将下列对象加入 `ScoreGame.uproject` 的 `Plugins` 数组，数组不存在时先创建，保留其他条目。

~~~json
{ "Name": "ModFramework", "Enabled": true }
~~~

3. 在 `Source/ScoreGame/ScoreGame.Build.cs` 构造函数末尾注册声明导出的模块，保留常规的 `Core`、`CoreUObject` 和 `Engine` 依赖。

~~~csharp
ExportMetadata.ConfigureExportModule(this, Target, ConditionalAddModuleDirectory);
~~~

4. 在游戏 `Config/DefaultGame.ini` 的 `[/Script/EngineSettings.GeneralProjectSettings]` 中保留稳定的 `ProjectID` 与 `ProjectVersion`，也可在**项目设置 → 项目 → 描述**中配置版本，例如 `1.0.0`。本例使用 `Config/DefaultGameMod.ini` 的默认行为，保留启动加载、选中全部合格 Mod、自动准备 World 和 Wasmtime。全新工程无需新增 INI 配置。

## 3. 开放计分板

新建 `Source/ScoreGame/Public/ScoreBoard.h`。API 负责读分，Hook 允许 Mod 在游戏改分后作出响应。

~~~cpp
#pragma once
#include "GameFramework/Actor.h"
#include "ModExportMacros.h"
#include "ScoreBoard.generated.h"

UCLASS(MinimalAPI)
class AScoreBoard : public AActor
{
    GENERATED_BODY()

public:
    MOD_EXPORT_API()
    int32 GetScore() const;

    MOD_EXPORT_HOOK(NoPre, NoOn)
    int32 ChangeScore(int32 Delta);

protected:
    void BeginPlay() override;

private:
    int32 Score = 0;
};
~~~

在 `Source/ScoreGame/Private/ScoreBoard.cpp` 中，等 Actor 开始游戏后调用一次改分操作。仅加标记不会触发改分。

~~~cpp
#include "ScoreBoard.h"

void AScoreBoard::BeginPlay()
{
    Super::BeginPlay();
    ChangeScore(10);
}

int32 AScoreBoard::ChangeScore(int32 Delta)
{
    Score += Delta;
    return Score;
}

int32 AScoreBoard::GetScore() const
{
    return Score;
}
~~~

## 4. 构建并交付 SDK

1. 按需重新生成 IDE 工程文件，以 **Win64 / Development Editor** 构建 `ScoreGameEditor`，然后打开游戏工程。若生成导出时报错，先处理首个声明或模块诊断。
2. 在前面保存的关卡中放置**一个** `ScoreBoard` Actor，保存关卡。点击关卡编辑器播放控件旁的 **Mod → 生成 Mod SDK**。等待完成，通过通知打开目录。
3. 在 `Saved/ModTools/DevelopmentSDK/<平台>/<插件>/` 下查看 `Manifest.json` 和 `Native/Include/SDK/Public/`。应有 `ScoreBoard.h`，并能在 `GameNativeSDK.h` 中找到 `UScoreBoardModBehavior` 别名和 `Hook_PostChangeScore`。生成 SDK 时工具会准备兼容的 WASI SDK 33，也可通过 `WASI_SDK_PATH` 提供。
4. 将完整生成插件、Editor 构建信息和游戏版本交给作者。在**另一个**工程中按[作者教程](ModAuthor.zh-CN.md)制作 ScoreEcho，或接收作者打包好的 `.mod`。

## 5. 查看效果

关闭游戏编辑器。将一份纯 WASM 文件直接放入 `ScoreGame/Binaries/Win64/Mods/`，目录不存在时先创建。重新打开关卡，以 Standalone 网络模式播放。在**输出日志**中依次筛选 `LogModLoader` 和 `ScoreEcho`。预期该 Actor 对应的 Mod 消息包含 `ScoreEcho score=10`。观察后停止 PIE。

若已挂载却没有消息，检查播放的关卡是否包含该 Actor、World 是否就绪、SDK 是否来自此构建。打包时出现平台选择器说明作者工程含有资产，需要[额外审批和匹配的内容后端](../Security.zh-CN.md)。

下一步可[接入提供者、存档和多人游戏](../GameDeveloperGuide.zh-CN.md)，并[选择发行流程](../Reference/Tools.zh-CN.md)。
