<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](ModAuthor.md) | 简体中文

# 制作第一个 Mod

[文档首页](../README.zh-CN.md) · [SDK 指南](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md) · [故障排查](../Troubleshooting.zh-CN.md) · [常见问题](../FAQ.zh-CN.md)

**ScoreEcho** 会在游戏改分后把新分数打到日志里。整篇教程只写编译成 WASM 的 C++20 代码，不需要 Cook 资产，也不需要编译游戏源码。 如果游戏支持 Lua，也可以从[最小 Lua 示例](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md#lua)入手。

```mermaid
flowchart LR
  SDK[游戏 SDK] --> Code[ScoreEchoBehavior.h] --> Build[打包Mod]
  Build --> File[ScoreEcho-1.0.0.mod] --> Game[游戏日志]
```

## 1. 获取配套 SDK

先从游戏团队拿到 Windows x64 作者 SDK、对应的 UE Editor 构建信息，以及开启日志的配套开发版游戏。本例衔接[计分板接入教程](GameDeveloper.zh-CN.md)。在包含 `DevelopmentEditor` 的插件目录里，检查 `Native/Include/SDK/Public/ScoreBoard.h`、同目录下的 `GameNativeSDK.h` 和 `Resources/Toolchains/Wasm/` 是否齐全，并确认 SDK 已经公开 `UScoreBoardModBehavior`、`Hook_PostChangeScore` 和 `GetScore()`。

这些符号名仅用于本教程；换成其他游戏时，父类、回调、API 和触发方式都以对应游戏提供的 SDK 为准。UMF 发行页只发布框架本身，游戏 SDK 由各游戏团队单独分发。

## 2. 创建空工程

1. 安装平台、架构和 BuildId 均匹配的指定编辑器。在**游戏 → 空白**里新建名为 `ScoreEcho` 的**蓝图**工程，不要勾选初学者内容，创建后关闭编辑器。WASM 编译器随 SDK 自带，不需要单独配 C++ 工程。
2. 把整个 SDK 插件目录复制进 `ScoreEcho/Plugins/`；如果 SDK 包含多个插件，把其 `Plugins/` 下的内容一并拷过去。重新打开工程，在**编辑 → 插件**里启用这些插件并按提示重启，关卡编辑器工具栏上就会出现 **打包Mod** 按钮。
3. 本例不要往 `Content/` 下存地图或任何资产。手动建好下面的 `Source/` 目录结构即可——SDK 会直接扫描这些头文件，不需要创建游戏模块或 `.Build.cs`。

~~~text
ScoreEcho/
  ScoreEcho.uproject
  Plugins/<SDK plugin>/
  Content/
  Source/ScoreEcho/Public/ScoreEchoBehavior.h
~~~

## 3. 编写行为

把下面这段代码保存为 `Source/ScoreEcho/Public/ScoreEchoBehavior.h`。注意把 `.generated.h` 放在最后一个 `#include`，打包器会自动生成该文件，并根据你的覆写自动推断需要订阅的 Hook。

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

这个回调会在改分成功后执行，`GetScore()` 会直接作用在触发回调的那个 Actor 上。这里不需要手动注册、查找对象，也不用写 `Extensions.json`。

## 4. 打包并安装

1. 点击 **打包Mod**。因为工程里没有资产，打包器会跳过平台选择。在干净的输出目录下首次打包成功后，会生成 `Saved/PackagedMods/ScoreEcho-1.0.0.mod`。后续发布新版本时，请保留 `Config/DefaultGame.ini` 里的 `[Mod] Guid` 不变。
2. 如果报错，看 `Saved/ModPackaging/<任务>/Result.json` 和 `Editor.log`。如果弹出 Cook 提示，检查一下是不是混进了模板内容或已保存的关卡。
3. 关掉游戏，按发行方的说明把包放进对应目录。Windows 打包游戏默认是放到实际游戏可执行文件旁的 `Mods/` 目录下；用教程里的 PIE 宿主则是放到 `<游戏>/Binaries/Win64/Mods/`。验证时先只留这一个版本。
4. 启动配套游戏并进入计分板关卡，里面的 Actor 开局会加 10 分。在游戏日志或 PIE 输出日志里搜索 `ScoreEcho score=10`。如果没看到，先查 `LogModLoader` 确认包有没有正常加载，再去排查回调逻辑。

接下来可以继续读 [SDK 指南](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.zh-CN.md)，了解蓝图版写法、资产打包、依赖声明和分发流程；分享包前别忘了核对[兼容性](../Compatibility.zh-CN.md)。
