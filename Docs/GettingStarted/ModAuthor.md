<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](ModAuthor.zh-CN.md)

# Make your first Mod

[Documentation](../README.md) · [SDK guide](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md) · [Troubleshooting](../Troubleshooting.md) · [FAQ](../FAQ.md)

**ScoreEcho** logs the scoreboard's value whenever the score changes. This walkthrough sticks to C++20 compiled to WASM, so you won't need to cook assets or build the game from source. If your game supports Lua, you can also start with [a minimal Lua Mod](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md#lua).

```mermaid
flowchart LR
  SDK[Game SDK] --> Code[ScoreEchoBehavior.h] --> Build[打包Mod]
  Build --> File[ScoreEcho-1.0.0.mod] --> Game[Game log]
```

## 1. Get the right SDK

Get a Windows x64 author SDK, its exact UE Editor build info, and a matching development game build (with logs enabled) from the game team. This tutorial pairs with the [scoreboard integration](GameDeveloper.md). Inside the plugin that ships `DevelopmentEditor`, verify you have `Native/Include/SDK/Public/ScoreBoard.h`, `GameNativeSDK.h`, and `Resources/Toolchains/Wasm/`, and check that the SDK exports `UScoreBoardModBehavior`, `Hook_PostChangeScore`, and `GetScore()`.

Those symbol names are specific to this tutorial—any other game will provide its own behavior parents, callbacks, APIs, and triggers. Remember that UMF releases only ship the framework itself; each game team distributes its own SDK separately.

## 2. Create an empty project

1. Install the exact UE Editor specified by the game team (matching platform, architecture, and BuildId). Create a **Games → Blank → Blueprint** project named `ScoreEcho` without Starter Content, then close the Editor. You don't need a separate C++ toolchain here because the SDK bundles the WASM compiler.
2. Copy the entire SDK plugin folder into `ScoreEcho/Plugins/` (if the SDK ships multiple plugins, copy everything under its `Plugins/` together). Reopen the project, enable the SDK plugins under **Edit → Plugins**, and restart if prompted. You should now see **打包Mod** on the Level Editor toolbar.
3. Leave `Content/` empty—no saved maps or assets for this tutorial. Create the `Source/` directory structure below by hand; the SDK picks these files up directly, so no game module or `.Build.cs` is needed.

~~~text
ScoreEcho/
  ScoreEcho.uproject
  Plugins/<SDK plugin>/
  Content/
  Source/ScoreEcho/Public/ScoreEchoBehavior.h
~~~

## 3. Write the behavior

Save the code below as `Source/ScoreEcho/Public/ScoreEchoBehavior.h`. Keep the `.generated.h` include last—the packager generates it automatically and infers the hook subscription from your override.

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

This callback fires after `ChangeScore` succeeds, and `GetScore()` reads directly from the Actor that triggered it. No manual registration, object lookup, or `Extensions.json` is required here.

## 4. Package and install

1. Click **打包Mod**. Because the project has no assets, the packager skips the target picker. On the first clean run, you should get `Saved/PackagedMods/ScoreEcho-1.0.0.mod`. Keep `[Mod] Guid` in `Config/DefaultGame.ini` unchanged across future releases of your Mod.
2. If packaging fails, inspect `Saved/ModPackaging/<task>/Result.json` and `Editor.log`. If it asks you to cook, double-check that no template content or saved level slipped into `Content/`.
3. Close the game and install the `.mod` according to the publisher's instructions. For the default Windows packaged layout, drop it directly into `Mods/` next to the real game executable; for the tutorial's PIE host, use `<game>/Binaries/Win64/Mods/`. Keep only one version there for now.
4. Launch the matching game and load the scoreboard level—its Actor adds 10 points on start. Search the game log (or PIE Output Log) for `ScoreEcho score=10`. If nothing shows up, check `LogModLoader` first to make sure the package actually loaded before debugging the callback.

Next, head over to the [SDK guide](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md) to try the Blueprint equivalent, cooked content, dependencies, and distribution—and check [Compatibility](../Compatibility.md) before sharing your `.mod`.
