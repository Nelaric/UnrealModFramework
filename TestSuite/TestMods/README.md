<!-- Copyright (c) 2026 Nelaric Contributors -->

# TestSuite 测试 Mod

`Source/ModA`、`Source/ModB` 和 `Source/ModC` 是独立的原生扩展工程。它们包含真实生成的 `UnitTests.modextensionsabi.h`，使用同一个 `UMF_RegisterExtensionsV1` 接口。CMake 从作者提供的 SDK 目录查找头文件，构建输出供正式 Mod 打包工具使用。

| 工程 | 当前代码 | 包加载验收 |
| --- | --- | --- |
| ModA | Pre 处理器把收到的增量增加 10 | 将输入 10 改为 20，宿主 Actor 从 100 变为 120，原函数执行一次。 |
| ModB | 订阅值变化 Event，按 World 保存计数和末次载荷，在关闭回调中释放状态 | 两个 World 分别发布不同值，订阅及卸载仅影响所属 World。后续需要为计数增加可观察的测试业务接口。 |
| ModC | Post 回调返回明确的回调失败 | 未获授权时拒绝注册。授权后错误传播到调用方，并保留原函数已提交的结果。 |

`Packages` 保存通过正式工具制作的目标平台 `.mod`。制作前确定本次宿主使用的 UE 版本、平台、架构、Pak 基础发布和契约。通过作者工具 Cook 并打包，保存实际的 Cook Receipt、基础 Asset Registry 和扩展清单。生成库只在与宿主使用同一份契约时可用于该组测试。

完整验收在具备实际挂载条件时，通过 ModLoader 发现和加载包，检查重复加载、依赖和注册。多 Mod 用例再检查 API、Hook、Event 和服务的实际业务结果及卸载后的旧引用。内容组需要合法的 Cooked 资产，覆盖提供、替换、禁用、优先级和回退。Patch 组还需要宿主登记 Actor、组件和数据锚点，观察应用、撤销和再次激活。归档负向用例使用匹配包的临时副本，并核对指定阶段的错误。

当前 `Packages` 为空。SDK 契约尚不能完整投影 TestSuite 的 Actor API，尚未制作匹配的宿主发布及预制包。基于挂载的用例需要这些产物和确定的跨平台执行规则。
