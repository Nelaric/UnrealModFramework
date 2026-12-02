<!-- Copyright (c) 2026 Nelaric Contributors -->

# TestSuite 测试 Mod

`Source/ModA`、`Source/ModB` 和 `Source/ModC` 是独立的原生扩展工程。它们包含真实生成的 `UnitTests.modextensionsabi.h`，使用同一个 `UMF_RegisterExtensionsV1` 接口。CMake 从作者提供的 SDK 目录查找头文件，构建输出供正式 Mod 打包工具使用。

| 工程 | 当前代码 | 包加载验收 |
| --- | --- | --- |
| ModA | Pre 处理器把收到的增量增加 10 | 将输入 10 改为 20，宿主 Actor 从 100 变为 120，原函数执行一次。 |
| ModB | 订阅值变化 Event，记录各原生会话的回调、计数、载荷和关闭顺序 | 两个 World 依次发布 11、22、33。第一个 World 关闭后，只有第二个收到 44，两个订阅分别关闭一次。 |
| ModC | Post 回调返回明确的回调失败 | 未获授权时拒绝注册。授权后错误传播到调用方，并保留原函数已提交的结果。 |

`Packages` 保存通过正式工具制作的目标平台 `.mod`。制作前确定本次宿主使用的 UE 版本、平台、架构、Pak 基础发布和契约。通过作者工具 Cook 并打包，保存实际的 Cook Receipt、基础 Asset Registry 和扩展清单。生成库只在与宿主使用同一份契约时可用于该组测试。

完整验收在具备实际挂载条件时，通过 ModLoader 发现和加载包，检查重复加载、依赖和注册。多 Mod 用例再检查 API、Hook、Event 和服务的实际业务结果及卸载后的旧引用。内容组需要合法的 Cooked 资产，覆盖提供、替换、禁用、优先级和回退。Patch 组还需要宿主登记 Actor、组件和数据锚点，观察应用、撤销和再次激活。归档负向用例使用匹配包的临时副本，并核对指定阶段的错误。

Game 入口发现三个独立的功能用例。每个用例在单独的 Game 进程中用正式的 ModLoader 加载一个包。输入目录为 `Packages/<UBT 平台>/<架构>/`，例如 `Packages/Win64/x64/`。

- `Stage/` 保存同一 UE 版本和目标的完整 Development Pak 发布，保留可执行文件旁的 `ModRuntimeRelease.json`。运行器复制暂存目录，并用本次生成宿主的 UBT 回执指向的单体可执行文件启动测试。发布中的原件不会被修改。
- `AssetRegistry.bin` 来自该基础发布，其 SHA-256 必须与发布记录一致。`Mods/ModA.mod`、`Mods/ModB.mod`、`Mods/ModC.mod` 分别使用 ID `moda`、`modb`、`modc`，声明对应 Hook 或 Event 的生成签名。
- ModA 需要 ChangeValue 的基础和 ModifyInputs 授权。ModC 的测试包声明 ChangeValue 契约，并把基础授权留给 World 注册阶段检查。用例分别传入空授权和所需授权，核对原生入口观察到的拒绝与成功。

当前仓库未提供 Cooked 发布和这三个包。缺少共享发布时，三个用例均计为未运行。单个包缺失只阻塞对应的用例。报告将未运行计入错误，包加载失败或业务结果错误也会使 CI 失败。
