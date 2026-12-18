<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](GameDeveloper.zh-CN.md)

# Give a game its first Mod Hook

[Documentation](../README.md) · [Game developer guide](../GameDeveloperGuide.md) · [Troubleshooting](../Troubleshooting.md) · [FAQ](../FAQ.md)

**Goal** — Run a standalone game with a scoreboard Actor and have a Mod log the new score whenever the game changes it. You will create both the Actor and the Mod across these two tutorials; neither is bundled with the repository.

```mermaid
flowchart LR
  A[Game Actor] --> B[Development Editor] --> C[Author SDK]
  C --> D[ScoreEcho-1.0.0.mod] --> E[Standalone PIE]
```

## 1. Prepare a game project

Start on a Windows x64 machine with UE 5.6.1, its MSVC C++ toolchain, and the Windows SDK installed. Create a working **Games → Blank → C++** project (say, `ScoreGame`), or use an existing C++ module. Save a playable level, close the Editor, and leave the default project settings as they are. This walkthrough sticks to Windows PIE in **Standalone** net mode, the core plugin, and pure WASM.

## 2. Install the plugin

1. If a [release](https://github.com/Nelaric/UnrealModFramework/releases) ships a `Windows-x86_64` archive, use it alongside the docs from that same tag. If you are working from a repository checkout, [build ModTool and export the development plugins](../GameDeveloperGuide.md#install-modframework) from that revision. Keep the exported directory intact.
2. Copy `ModFramework/` into `ScoreGame/Plugins/` so that `Plugins/ModFramework/ModFramework.uplugin` exists. Then add the entry below to the `Plugins` array in `ScoreGame.uproject` (create the array if it isn't there yet, and leave existing entries alone):

~~~json
{ "Name": "ModFramework", "Enabled": true }
~~~

3. At the end of the constructor in `Source/ScoreGame/ScoreGame.Build.cs`, register the module that owns your exports while keeping the usual `Core`, `CoreUObject`, and `Engine` dependencies:

~~~csharp
ExportMetadata.ConfigureExportModule(this, Target, ConditionalAddModuleDirectory);
~~~

4. In `Config/DefaultGame.ini`, keep `ProjectID` and `ProjectVersion` stable under `[/Script/EngineSettings.GeneralProjectSettings]`. You can set the version (for example `1.0.0`) under **Project Settings → Project → Description**. For this tutorial, the defaults in `Config/DefaultGameMod.ini` work out of the box—startup loading, selecting all eligible Mods, World preparation, and Wasmtime are already on—so a blank project needs no extra INI entries.

## 3. Expose the scoreboard

Create `Source/ScoreGame/Public/ScoreBoard.h`. The API lets Mods read the current score, and the Hook lets them react right after the game updates it.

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

In `Source/ScoreGame/Private/ScoreBoard.cpp`, call `ChangeScore` once after `Super::BeginPlay()`—the export macro only wires up the hook point; gameplay still has to call the function.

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

1. Regenerate IDE project files if needed, build `ScoreGameEditor` for **Win64 / Development Editor**, and open the project. If export generation reports an error, fix the first declaration or module diagnostic before launching the Editor.
2. Drop **one** `ScoreBoard` Actor into your saved level and save it. In the Level Editor toolbar next to PIE, click **Mod → 生成 Mod SDK**, wait for it to finish, and open the output folder from the notification.
3. Under `Saved/ModTools/DevelopmentSDK/<platform>/<plugin>/`, verify that `Manifest.json` and `Native/Include/SDK/Public/` were generated. You should see `ScoreBoard.h` in the include directory, and both the `UScoreBoardModBehavior` alias and `Hook_PostChangeScore` inside `GameNativeSDK.h`. Assembling the SDK requires a compatible WASI SDK 33, which the tool can provision automatically or read from `WASI_SDK_PATH`.
4. Hand off the entire generated plugin along with your Editor build info and game version to the mod author. Now walk through [Make your first Mod](ModAuthor.md) in a **second** project, or get the resulting `.mod` back from the author.

## 5. See the result

Close the game Editor, then drop a copy of the pure WASM `.mod` file directly into `ScoreGame/Binaries/Win64/Mods/` (creating the folder if it doesn't exist). Reopen the level and run PIE in **Standalone** net mode. Open the **Output Log**, filter for `LogModLoader` to verify it loaded, then filter for `ScoreEcho`—you should see `ScoreEcho score=10` logged for the Actor. Stop PIE once you've confirmed it.

If the package mounts without logging anything, double-check that you launched the level containing the `ScoreBoard` Actor, that the World finished preparing, and that the SDK was generated from this exact build. If the packager popped up a target picker earlier, the author project has assets in it, which require [explicit approval and a matching content backend](../Security.md).

From here, move on to [providers, saves, and multiplayer](../GameDeveloperGuide.md) or review the [release workflow](../Reference/Tools.md).
