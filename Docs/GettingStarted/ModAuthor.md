<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](ModAuthor.zh-CN.md)

# Make your first Mod

[Documentation](../README.md) · [SDK guide](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md) · [Troubleshooting](../Troubleshooting.md) · [FAQ](../FAQ.md)

**ScoreEcho** logs a score after a change. This tutorial uses only C++20 compiled to WASM. You can finish it without cooking assets or building the game from source.

```mermaid
flowchart LR
  SDK[Game SDK] --> Code[ScoreEchoBehavior.h] --> Build[打包Mod]
  Build --> File[ScoreEcho-1.0.0.mod] --> Game[Game log]
```

## 1. Get the right SDK

Ask the game team for a Windows x64 author SDK, its exact UE Editor build and a matching development game with logs enabled. This example assumes the [scoreboard integration](GameDeveloper.md). Look under the plugin containing `DevelopmentEditor` for `Native/Include/SDK/Public/ScoreBoard.h`, `GameNativeSDK.h` and `Resources/Toolchains/Wasm/`. Check that the SDK publishes `UScoreBoardModBehavior`, `Hook_PostChangeScore` and `GetScore()`.

These names belong to the tutorial. Another game must supply its own matching parent, callback, API and trigger. UMF releases contain the framework. Game teams distribute their SDKs separately.

## 2. Create an empty project

1. Install the specified Editor, matching the platform, architecture and BuildId. In **Games → Blank**, create a **Blueprint** project named `ScoreEcho` without Starter Content. The SDK provides the WASM compiler. Close the Editor.
2. Copy the whole SDK plugin into `ScoreEcho/Plugins/`. For a multi-plugin SDK copy all entries of its `Plugins/` together. Enable the supplied plugins under **Edit → Plugins** and restart if prompted. Look for **打包Mod** on the Level Editor toolbar.
3. Keep `Content/` free of saved maps and assets for this exercise. Create the source directories below by hand. The SDK collects these files directly. No game module or `.Build.cs` is needed for this header.

~~~text
ScoreEcho/
  ScoreEcho.uproject
  Plugins/<SDK plugin>/
  Content/
  Source/ScoreEcho/Public/ScoreEchoBehavior.h
~~~

## 3. Write the behavior

Save this as `Source/ScoreEcho/Public/ScoreEchoBehavior.h`. Keep the generated include last. The packager creates it and infers the subscription from the override.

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

The callback runs after a successful operation. `GetScore()` uses the Actor that triggered it. No explicit registration, object lookup or `Extensions.json` is needed here.

## 4. Package and install

1. Choose **打包Mod**. Without assets the packager skips the target picker. On the first successful build in a fresh output directory, expect `Saved/PackagedMods/ScoreEcho-1.0.0.mod`. Preserve `[Mod] Guid` in `Config/DefaultGame.ini` across releases.
2. For errors, read `Saved/ModPackaging/<task>/Result.json` and `Editor.log`. If asked to cook, check for template content or a saved level. An asset package needs publisher approval of its hash.
3. Close the game. Follow the publisher's installation instructions. With the default Windows packaged layout put the file directly in `Mods/` beside the actual game executable. For the tutorial's PIE host use `<game>/Binaries/Win64/Mods/`. Keep a single version for this exercise.
4. Start the matching game and open the scoreboard level. Its Actor adds ten points on start. Look for `ScoreEcho score=10` in the game log or PIE Output Log. If absent, check the `LogModLoader` result before debugging the callback.

Next, use the [SDK guide](../../UnrealPlugins/ModFramework/Tools/ModSDKTool/Resources/DevelopmentEditor/README.md) for the equivalent Blueprint, content, dependencies and distribution. Check [compatibility](../Compatibility.md) before sharing a package.
