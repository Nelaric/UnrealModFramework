<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](GameDeveloper.md) | 简体中文

# 为游戏开放第一个 Mod Hook

[文档首页](../README.zh-CN.md) · [游戏开发者指南](../GameDeveloperGuide.zh-CN.md) · [故障排查](../Troubleshooting.zh-CN.md) · [常见问题](../FAQ.zh-CN.md)

**目标**：在单机游戏里放一个计分板 Actor，游戏改分之后，由 Mod 把最新分数打到日志里。计分板和 Mod 都会在这两篇教程里亲手创建，仓库里不附带现成资产。

```mermaid
flowchart LR
  A[游戏 Actor] --> B[Development Editor] --> C[作者 SDK]
  C --> D[ScoreEcho-1.0.0.mod] --> E[Standalone PIE]
```

## 1. 准备游戏工程

准备一台 Windows x64 开发机，装好 UE 5.6.1、配套 MSVC C++ 工具链和 Windows SDK。新建一个能正常运行的 UE **游戏 → 空白 → C++** 工程（比如 `ScoreGame`），也可以直接用已有 C++ 模块。保存一张可运行的关卡后关掉编辑器，项目设置保持默认即可。这篇教程只用到 Windows PIE 的 **Standalone** 网络模式、核心插件和纯 WASM。

## 2. 安装插件

1. 如果[发行页](https://github.com/Nelaric/UnrealModFramework/releases)提供了 `Windows-x86_64` 压缩包，直接下载并配合对应标签下的文档使用；如果是从仓库源码接入，先在当前修订上[构建 ModTool 并导出开发插件](../GameDeveloperGuide.zh-CN.md#安装-modframework)。复制时保持目录结构完整。
2. 把 `ModFramework/` 复制到 `ScoreGame/Plugins/` 下，确认 `Plugins/ModFramework/ModFramework.uplugin` 存在。然后在 `ScoreGame.uproject` 的 `Plugins` 数组里加上下面这条（如果没有 `Plugins` 字段就新建一个，原有条目保持不变）：

~~~json
{ "Name": "ModFramework", "Enabled": true }
~~~

3. 在 `Source/ScoreGame/ScoreGame.Build.cs` 构造函数末尾注册声明导出的模块，同时保留常规的 `Core`、`CoreUObject` 和 `Engine` 依赖：

~~~csharp
ExportMetadata.ConfigureExportModule(this, Target, ConditionalAddModuleDirectory);
~~~

4. 在 `Config/DefaultGame.ini` 的 `[/Script/EngineSettings.GeneralProjectSettings]` 下保持 `ProjectID` 和 `ProjectVersion` 稳定；版本号也可以在**项目设置 → 项目 → 描述**里设为例如 `1.0.0`。本例直接沿用 `Config/DefaultGameMod.ini` 的默认配置（启动加载、选中所有合格 Mod、自动准备 World 和 Wasmtime 默认都已开启），空白工程不需要额外添加 INI 条目。

## 3. 开放计分板

新建 `Source/ScoreGame/Public/ScoreBoard.h`。`GetScore` 是给 Mod 读分的 API，`ChangeScore` 的 Hook 则让 Mod 能在改分之后收到回调。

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

再在 `Source/ScoreGame/Private/ScoreBoard.cpp` 里，等 `Super::BeginPlay()` 跑完后调用一次 `ChangeScore`。光打标记不会自动触发改分，还是得由游戏逻辑实际调用。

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

1. 按需重新生成 IDE 工程文件，以 **Win64 / Development Editor** 编译 `ScoreGameEditor` 后打开工程。如果导出阶段报错，先按第一条声明或模块诊断修完再进编辑器。
2. 往刚才保存的关卡里拖入**一个** `ScoreBoard` Actor 并保存。点击关卡编辑器播放按钮旁的 **Mod → 生成 Mod SDK**，等生成完成，点通知打开输出目录。
3. 检查 `Saved/ModTools/DevelopmentSDK/<平台>/<插件>/` 下有没有 `Manifest.json` 和 `Native/Include/SDK/Public/`：include 目录里应当有 `ScoreBoard.h`，`GameNativeSDK.h` 里能找到 `UScoreBoardModBehavior` 别名和 `Hook_PostChangeScore`。组装 SDK 需要兼容的 WASI SDK 33，工具可以自动下载准备，也可以通过 `WASI_SDK_PATH` 手动指定。
4. 把整个生成出来的插件目录，连同 Editor 构建信息和游戏版本号一并交给作者。接下来在**另一个**工程里按[作者教程](ModAuthor.zh-CN.md)做出 ScoreEcho，或者直接拿作者打好的 `.mod` 包。

## 5. 查看效果

先关掉游戏编辑器，把这份纯 WASM `.mod` 文件直接放进 `ScoreGame/Binaries/Win64/Mods/`（目录没有就新建一个）。重新打开关卡，用 **Standalone** 网络模式启动 PIE。在**输出日志**里先筛 `LogModLoader` 确认包已加载，再筛 `ScoreEcho`，就能看到这个 Actor 对应的日志里有 `ScoreEcho score=10`。验证完即可停止 PIE。

如果包挂载成功却没看到日志，检查一下当前进的是不是放了 `ScoreBoard` 的关卡、World 有没有就绪，以及 SDK 是不是从这次构建生成的。要是之前打包时弹出了平台选择器，说明作者工程里带了资产，需要[匹配 Cook 目标和内容后端](../Compatibility.zh-CN.md)。

下一步可以继续阅读[提供者、存档与多人游戏](../GameDeveloperGuide.zh-CN.md)，或者查看[发行流程](../Reference/Tools.zh-CN.md)。
