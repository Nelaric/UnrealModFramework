<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](GameDeveloper.zh-CN.md)

# Give a game its first Mod Hook

[Documentation](../README.md) · [Game developer guide](../GameDeveloperGuide.md) · [Troubleshooting](../Troubleshooting.md) · [FAQ](../FAQ.md)

**Goal** — Start a standalone game with a scoreboard. A Mod logs the score after the game changes it. You create the Actor and the Mod in these two tutorials. Neither is a bundled asset.

```mermaid
flowchart LR
  A[Game Actor] --> B[Development Editor] --> C[Author SDK]
  C --> D[ScoreEcho-1.0.0.mod] --> E[Standalone PIE]
```

## 1. Prepare a game project

Use a Windows x64 development machine with UE 5.6.1, its MSVC C++ toolchain and Windows SDK. Start with a working UE **Games → Blank → C++** project, for example `ScoreGame`, or use your own C++ module. Save a playable level, close the Editor and keep the original project settings. This route uses Windows PIE in **Standalone** net mode, the core plugin and WASM only.

## 2. Install the plugin

1. If a [release](https://github.com/Nelaric/UnrealModFramework/releases) provides a `Windows-x86_64` archive, use it with the documentation at the same tag. For a checkout, [build ModTool and export the development plugins](../GameDeveloperGuide.md#install-modframework) from that revision. Keep each distribution intact.
2. Copy `ModFramework/` into `ScoreGame/Plugins/`. You should have `Plugins/ModFramework/ModFramework.uplugin`. Add the following object to the `Plugins` array of `ScoreGame.uproject`, creating the array if absent. Keep other entries.

~~~json
{ "Name": "ModFramework", "Enabled": true }
~~~

3. At the end of the constructor in `Source/ScoreGame/ScoreGame.Build.cs`, register the module that owns the exports. Keep the normal `Core`, `CoreUObject` and `Engine` dependencies.

~~~csharp
ExportMetadata.ConfigureExportModule(this, Target, ConditionalAddModuleDirectory);
~~~

4. In the game’s `Config/DefaultGame.ini` under `[/Script/EngineSettings.GeneralProjectSettings]`, keep `ProjectID` and `ProjectVersion` stable. You can set the version, for example `1.0.0`, in **Project Settings → Project → Description**. For this exercise the defaults in `Config/DefaultGameMod.ini` suffice. Leave startup loading, selection of all eligible Mods, World preparation and Wasmtime enabled. A blank project needs no new INI entries.

## 3. Expose the scoreboard

Add `Source/ScoreGame/Public/ScoreBoard.h`. The API reads a value. The Hook allows a response after the game changes it.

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

In `Source/ScoreGame/Private/ScoreBoard.cpp`, call the operation once after the Actor has begun play. The marker alone never changes a score.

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

## 4. Build and hand off the SDK

1. Regenerate IDE project files as needed. Build `ScoreGameEditor` for **Win64 / Development Editor**, then open the game. If generation reports an export error, fix the first declaration or module diagnostic before opening the Editor.
2. Place **one** `ScoreBoard` Actor in the saved level. Save it. In the Level Editor toolbar by PIE, open **Mod → 生成 Mod SDK**. Wait for completion and open the directory from the notification.
3. Under `Saved/ModTools/DevelopmentSDK/<platform>/<plugin>/`, check `Manifest.json` and `Native/Include/SDK/Public/`. Look for `ScoreBoard.h` in the include directory. Find the `UScoreBoardModBehavior` alias and `Hook_PostChangeScore` in `GameNativeSDK.h`. SDK assembly needs a compatible WASI SDK 33, provisioned by the tool or supplied through `WASI_SDK_PATH`.
4. Give the entire generated plugin, Editor build and game version to the author. Follow [Create ScoreEcho](ModAuthor.md) in a **second** project or ask the author for the resulting `.mod`.

## 5. See the result

Close the game Editor. Put one copy of the pure WASM file directly in `ScoreGame/Binaries/Win64/Mods/`, creating that directory if needed. Reopen the level and play in Standalone net mode. In **Output Log**, filter for `LogModLoader` and then `ScoreEcho`. Expect the Mod's message to contain `ScoreEcho score=10` for the Actor. Stop PIE after the observation.

If the package mounts but nothing appears, check that you played the level containing the Actor, the World became ready and the SDK matches this build. A target picker during packaging means the author project contains assets. Those need [additional approval and a matching backend](../Security.md).

Next, [integrate providers, saves and multiplayer](../GameDeveloperGuide.md) and [choose the release workflow](../Reference/Tools.md).
