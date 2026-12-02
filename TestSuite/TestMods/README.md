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

Game 入口按脚本发现各项用例。每个包场景使用独立的 Game 进程、测试目录和用户目录。输入目录为 `Packages/<UBT 平台>/<架构>/`，例如 `Packages/Win64/x64/`。

- `Stage/` 保存同一 UE 版本和目标的完整 Development Pak 发布，保留可执行文件旁的 `ModRuntimeRelease.json`。运行器复制暂存目录，并用本次生成宿主的 UBT 回执指向的单体可执行文件启动测试。发布中的原件不会被修改。
- `AssetRegistry.bin` 来自该基础发布，其 SHA-256 必须与发布记录一致。`Mods/ModA.mod`、`Mods/ModB.mod`、`Mods/ModC.mod` 分别使用 ID `moda`、`modb`、`modc`，声明对应 Hook 或 Event 的生成签名。
- ModA 需要 ChangeValue 的基础和 ModifyInputs 授权。ModC 的测试包声明 ChangeValue 契约，并把基础授权留给 World 注册阶段检查。用例分别传入空授权和所需授权，核对原生入口观察到的拒绝与成功。

### 生命周期、内容和 Patch 的输入

下表中的工程位于 `TestMods/Source`。每个工程提供内容插件描述文件和正式打包器的 `Extensions.json` 输入。版本均为 `1.0.0`，Mod ID 是插件名的小写形式。

| 包 | 测试使用的行为 |
| --- | --- |
| Provider、Consumer | 两个独立包的生命周期蓝图继承 `UModTestPackageInstance`。Provider 注册分数服务，Consumer 在 Bind 时获取令牌。游戏就绪后调用该服务，服务 Actor 从 100 变为 113。另一次宿主 API 调用将独立的宿主 Actor 改为 107。 |
| Catalog、Overlay、Rival | 提供、替换或禁用逻辑内容。同优先级冲突需要宿主选择胜者。宿主拒绝可选的 BP_Reject 资产后返回默认 Actor 类。 |
| Patch | 在同一个宿主锚点生成 Actor、挂接组件并提供值为 37 的数据资产。卸下和重新登记锚点后核对归属和激活代次。 |
| DependentPatch | 所需的后继关系指向未声明的 Patch，World 准备应给出具体的依赖错误。 |
| BrokenPatch | 第二个 Actor 的类型无法履行声明的服务。用例比对真实 Actor 的创建和销毁记录，并检查失败后已清理两次生成的效果。 |

在安装了本次 TestSuite 宿主模块和对应开发 SDK 的独立作者工程中，将表中八个内容插件和 ModA、ModB、ModC 放入 `Plugins`。启用 UE 的 Python 编辑器支持，在空的夹具内容目录运行 `TestMods/Source/AuthorAssets.py`，生成并保存蓝图、组件和数据资产。用官方 `ModPackage` 命令或开发编辑器对每个插件分别 Cook 和打包，选择该插件的 `Extensions.json` 和本次 SDK 的 `SdkContract.json`。ModA、ModB、ModC 另传入从相应 CMake 工程构建的原生扩展库。打包器据此填写实际签名。将生成的 `Provider.mod` 等包放在相应平台的 `Mods/` 下。

归档负向用例从匹配发布的 `ModA.mod` 复制输入，只更改当前场景所需的字段或载荷。缓存故障在独立用户目录构造。卸载用例监视私有 Game 发布中的 `Mods/`，不会删除原始夹具。缺少 Cooked 发布或某个包时，仅依赖该输入的用例计为未运行，并计入错误。仓库本身不包含这些 Cooked 产物。
