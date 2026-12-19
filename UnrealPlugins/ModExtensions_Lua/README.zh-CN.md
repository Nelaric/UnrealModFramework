<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](README.md) | 简体中文

# 在 Mod 中使用 Lua

游戏方将 `ModExtensions_Lua` 与 `ModFramework` 一同安装，在项目中启用 Lua 插件，重新构建游戏并导出作者 SDK。所有打入同一 SDK 的目标都要启用相同的执行器。此插件自带官方 Lua 5.5.1 源码。游戏与 Mod 作者都不需要在机器上另装 Lua。

作者只需安装游戏发布的 SDK。将 SDK 里 `Resources/Authoring/` 下包含 `Generated/Game.lua` 的目录加入 LuaLS 的 `workspace.library`。这个文件提供编辑提示，避免把它复制进程序目录。裸方法名的提示来自整个游戏，只有当前来源对象公开的功能才能调用。

## 第一个脚本

在 Mod 工程下建立 `Scripts/Lua/Main.lua`。保存为 UTF-8，使用作者编辑器正常打包。纯程序包无需 Cook。每个文件按原有相对路径交付。目录名与文件主名使用 ASCII 字母、数字和下划线，以字母或下划线开头，扩展名使用小写 `.lua`。不要放入密钥、原生模块或字节码。

```lua
function ModInstance:OnModLoadCompleted()
    Mod.Log("Loaded")
end

function ModInstance:OnModWorldReady()
    Mod.Log("World ready")
end
```

会话按需实现 `OnModLoadCompleted`、`OnModRegister`、`OnModBind`、`OnModWorldReady`、`OnModWorldClosing` 和 `OnModBeforeUnload`。需要 World 的操作要等相应的调用阶段。文件顶层可以定义函数、设置顺序和加载本包模块，游戏访问只在有效回调内开放。

## 游戏行为和事件

以导出了 `ScoreBoard`、`GetScore` 和整数 `ChangeScore` Hook 的游戏为例。请用自己的 SDK 声明替换示例名称。游戏方可以用 `MOD_EXPORT_HOOK(AllowWrap, AllowModifyResult)` 明确开放 On 续调和 Post 修改结果。省略这些标记时沿用现有操作权限。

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

`GetScore()` 和 `self:GetScore()` 访问本次回调的来源对象。`other:GetScore()` 访问游戏 API 返回的指定对象。回调上下文和临时对象不能跨帧保存。对允许持有的对象，使用 `Mod.RetainReference`、`Mod.ValidateReference` 和 `Mod.ReleaseReference` 管理引用。通过 `Mod.FindObject(alias, type)`、`Mod.FindPlayerProvider(alias, type)`、`Mod.LoadClass(alias, type)` 和 `Mod.CreateObject(alias, type)` 访问游戏公开的别名。

- Pre 不返回值就保持输入，返回参数可以修改输入，多参数时按原顺序返回全部参数。`return Mod.Cancel(result)` 在获准时取消操作。
- Post 不返回值就保持结果，返回值可以改变结果。所有动作受游戏的阶段和授权限制。
- 进阶 On 包装回调中调用一次 `local result = Mod.Next(delta)`。可以在续调前后使用同一组局部变量。省略返回值会保留续调结果。下游已发生的游戏效果不会因脚本异常撤回。
- 在方法表上设置 `ScoreBoard.Order = { Hook_PreChangeScore = { Priority = 5 } }` 指定排序。还可以用 `Before`、`After` 列出其他 Mod 的小写 GUID。
- 用 `function ScoreBoard:Event_Changed(value)` 处理自动事件。也可以在 World 就绪后调用 `Mod.Subscribe("ScoreBoard.Changed", function(source, value) ... end)`，再用同一实例的 `Mod.Unsubscribe(handle)` 退订。事件名必须是 SDK 中存在的字符串字面量。

同一文件可以同时定义多种 SDK 父类的方法。打包器静态识别直接写出的冒号方法，每个相对路径和父类组合对应一个实现。普通表和作者自定义类型继续使用标准 Lua。文件在每个 Mod、每个 GameInstance 的独立环境中只执行一次。顶层 local 被同一文件的所有回调共享，包含不同 World。行为的 self 按实现与 World 隔离，会话类的 self 按实现与 GameInstance 隔离。`require("Utils.Counter")` 只查找当前 Mod 的 `Scripts/Lua/Utils/Counter.lua` 并缓存结果。

## 服务

在文件顶层声明提供者。服务方法按签名顺序接收参数，异步方法最后接收一次性完成函数。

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

使用已有接口时，第三个参数可以是已导入的接口名。打包器产出 `.modservice`，消费方将它放在工程根目录的 `Services/`，在合适的回调中用 `local inv = Mod.Service("Inventory")` 取得句柄。直接调用 `inv:Count("Potion")`，或使用 `inv:Query("Potion", function(value, failed) ... end)`。异步调用返回的票据可以交给 `Mod.CancelRequest(ticket)`。提供方使用 `done(nil, true)` 表示失败，使用 `Mod.Withdraw("Inventory")` 撤销服务。依赖名写成字面量，不需要手动编辑包清单。

## 社区脚本限制

开放部分基础函数、数学、表、UTF-8、受限字符串操作和包内 require。关闭系统 IO、调试、原生模块、动态代码加载和脚本自行调度的协程。游戏 API 通过 ModEnv 校验。虚拟机有内存、指令和时间预算，嵌套调用共享预算。耗尽额度会停止该 Lua 环境，普通回调错误按宿主规则处理。这是进程内解释器，原生操作的开销仍需游戏方控制。

初始限制为每个 Lua 环境分配最多 32 MiB。启动阶段限 500 万计费单位和 2 秒，单次最外层回调限 100 万计费单位和 50 毫秒，嵌套回调共享剩余额度。除 Lua 指令外，普通字符串查找、表元素搬移等原生操作会在调用前预估开销并扣减额度。需要自动计算长度的序列操作请使用没有自定义 `__len` 的表。时间限制在执行检查点生效，无法强行中断运行中的原生游戏方法。
