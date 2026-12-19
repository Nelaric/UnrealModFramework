<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Player.zh-CN.md)

# Install and update community Mods

[Documentation](../README.md) · [Compatibility](../Compatibility.md) · [Loading problems](../Troubleshooting.md#loading)

Start with a game that supports UMF and a compatible `.mod` file. Players do not need Unreal Editor, the author SDK, or a separate Lua installation. UMF accepts community Mods by default. Individual games can restrict sources or content.

## Choose a download

Check the game version, required Mods, and target platform on the author's release page. Install Mods and dependencies from sources you trust. The game runs Blueprints and loads assets directly. An integrity check cannot establish that the content is safe.

| Example file | When to use it |
| --- | --- |
| `ScoreEcho-1.0.0.mod` | A program-only package can work across compatible targets. The game must support every executor the Mod uses, including Lua if present. |
| `ScoreEcho-1.0.0-Win64-x64.mod` | A Windows x64 build with Blueprints or other UE assets. Other targets need their own files. |
| `ScoreEcho.modservice` | A service declaration for other authors. Players install the provider's `.mod` file. |

These examples use the SDK's default filenames. If a platform renames files, follow the target information on the download page.

## Install and enable

1. If the game offers Workshop subscriptions, an import button, or a Mod manager, follow its instructions. Enable the Mod and its required dependencies in the active profile.
2. For the default local folder, close the game first. On Windows and Linux, create `Mods/` next to the actual game executable and put the `.mod` file directly inside it. See [installation paths](../GameDeveloperGuide.md#install-and-admit-packages) for other platforms.
3. Start the game and enter the map or scenario the author specifies. Some Mods only take effect when you perform a particular action.

For example, a Windows game using the default folder could have this layout.

~~~text
Win64/
  ScoreGame.exe
  Mods/
    ScoreEcho-1.0.0.mod
~~~

## Update or remove

Back up saves that depend on the Mod first. For managed installs, use the same manager to switch versions or disable the Mod. For a manual install, close the game and move the old file out of `Mods/` before adding the update. The default scan rejects conflicting versions of the same Mod. Restart the game before loading your save.

If the update does not take effect, check whether your profile pins the old version and whether the required dependencies still match. For multiplayer, follow the server's Mod requirements. If a save reports a missing required Mod, restore the matching version and keep the original save.
