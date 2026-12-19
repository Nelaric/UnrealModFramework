<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](README.zh-CN.md)

# Lua Mods

Install `ModExtensions_Lua` next to `ModFramework`, enable it in the game project, build the game and export a new author SDK. Enable the same executors on all targets in one SDK. The plugin privately compiles Lua 5.5.1 from source. Authors only install the game SDK.

Add the SDK folder containing `Resources/Authoring/<key>/Generated/Game.lua` to LuaLS's `workspace.library`. Keep these declarations outside the executable script directory. Bare method completions cover the whole catalog. At runtime the current callback source determines which ones are available.

## First script

Create `Scripts/Lua/Main.lua` under the Mod project, save as UTF-8, and package with the author editor. A code-only Mod needs no cook. Source files ship with their relative paths intact. Use ASCII letters, digits and underscores for each directory and file stem, starting with a letter or underscore. Use the lowercase `.lua` extension. Keep secrets, native modules and bytecode out of the directory.

```lua
function ModInstance:OnModLoadCompleted()
    Mod.Log("Loaded")
end

function ModInstance:OnModWorldReady()
    Mod.Log("World ready")
end
```

Override any of `OnModLoadCompleted`, `OnModRegister`, `OnModBind`, `OnModWorldReady`, `OnModWorldClosing` and `OnModBeforeUnload`. World operations require the corresponding active scope. At file scope define functions, set ordering and import bundled modules. Game access requires a live callback.

## Behaviors and events

For a game exporting `ScoreBoard`, `GetScore` and an integer `ChangeScore` Hook, the same file can also contain these functions. Use the names in your SDK. For C++ exports the game can opt in to wrapping and Post replacement with `MOD_EXPORT_HOOK(AllowWrap, AllowModifyResult)`. Without those flags the existing operation policy is preserved.

```lua
function ScoreBoard:Hook_PreChangeScore(delta)
    self.changes = (self.changes or 0) + 1
    Mod.Log(tostring(GetScore()))
    return delta * 2
end

function ScoreBoard:Hook_PostChangeScore(score)
    local board = Mod.Source()
    Mod.Log(tostring(board:GetScore()))
end
```

`GetScore()` and `self:GetScore()` target the current source. Use `other:GetScore()` on a specific object returned by an API. Borrowed objects and bound methods expire with the call. For retainable objects use `Mod.RetainReference`, `Mod.ValidateReference` and `Mod.ReleaseReference`. Resolve game-approved aliases with `Mod.FindObject(alias, type)`, `Mod.FindPlayerProvider(alias, type)`, `Mod.LoadClass(alias, type)` and `Mod.CreateObject(alias, type)`.

- Pre may return all arguments in order to replace them, or use `return Mod.Cancel(result)` to cancel. A callback returning nothing preserves the current value.
- Post may return a replacement result. The game decides which stages and operations are authorized.
- For advanced wrapping, call `local result = Mod.Next(delta)` exactly once inside On. Locals survive across the downstream call. Returning nothing preserves its result. An error cannot undo committed game effects.
- Set `ScoreBoard.Order = { Hook_PreChangeScore = { Priority = 5 } }` to request ordering. Lists of other Mods' lowercase GUIDs may be passed in `Before` and `After`.
- Define `function ScoreBoard:Event_Changed(value)` for automatic delivery. Alternatively, once the World is ready, use `Mod.Subscribe("ScoreBoard.Changed", function(source, value) ... end)` with a literal published event name. The same instance can call `Mod.Unsubscribe(handle)`.

The packager discovers colon methods on SDK parents without running source code. One file can implement several parents. Each relative path and parent pair has its own identity. Ordinary tables and modules use standard Lua. The VM runs each file once per Mod and GameInstance. Top-level locals are shared by the file's callbacks across Worlds. Use `self` for per-implementation state in a specific World or in the persistent ModInstance. `require("Utils.Counter")` only loads and caches `Scripts/Lua/Utils/Counter.lua` from this Mod.

## Services

Declare a provider at file scope. Asynchronous methods take a single-use completion as their last argument.

```lua
Mod.Provide(ModInstance, "Inventory", {
    Count = "string -> int32",
    Query = "async string -> int32"
})

function ModInstance:Count(item)
    return 3
end

function ModInstance:Query(item, done)
    done(self:Count(item))
end
```

The third argument can also name an imported interface. Share the generated `.modservice` file with consumers. They put it in their project's `Services/` directory and call `local inv = Mod.Service("Inventory")` in an authorized callback. Use `inv:Count("Potion")` or `inv:Query("Potion", function(value, failed) ... end)`. Use the returned async ticket with `Mod.CancelRequest(ticket)`. Providers may call `done(nil, true)` to fail a request or `Mod.Withdraw("Inventory")` to withdraw a service. Literal references let the packager collect dependencies automatically.

## Community scripts

The available libraries are a restricted base, math, table, UTF-8, selected string operations and package-local require. System IO, debug, native modules, dynamic code loading and guest-managed coroutines are unavailable. ModEnv checks all game access. Nested calls share VM heap, instruction and time limits. Resource exhaustion disables the affected interpreter. Ordinary callback failures use the host's error handling. The interpreter runs in process, so game authors must also bound the cost of native operations.

The starting limits are 32 MiB of Lua allocations, 5 million work units and 2 seconds at startup, and 1 million work units and 50 ms for an outer callback. Nested callbacks share the remaining budget. The interpreter charges for instructions and estimates the work of native operations such as plain substring searches and table moves before running them. Sequence operations that infer the length require a table without a custom `__len`. Deadlines are checked at execution checkpoints and cannot preempt a native game call.
