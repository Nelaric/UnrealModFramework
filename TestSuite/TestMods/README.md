<!-- Copyright (c) 2026 Nelaric Contributors -->

# TestSuite 测试 Mod

Game 用例通过统一夹具提供器按名称取得发布包。行为用例通过公开加载接口验证实际行为。打包专属用例验证目标、归档、签名与缓存。

| 夹具 | 运行时行为 |
| --- | --- |
| ModA | Pre Hook 修改输入，宿主 Actor 从 100 变为 120，原函数执行一次。复用包内 Cook 资产验证卸载通知、卸载完成和持有引用时的延迟卸载。 |
| ModB | 两个 World 独立接收 Event，停止第一个 World 后，只有第二个 World 接收后续事件。两个会话各关闭一次。 |
| ModC | Hook 权限拒绝、授予后成功注册、Post 错误传播及原函数提交保留。 |

## 真实发布输入

Development CI 使用 [UMFCITestMod Release](https://github.com/Nelaric/UMFCITestMod/releases) 中固定版本的 Windows 和 Linux Pak 测试发行。Editor 在早期元数据之外发布独立的测试输入产物。正式 Game 启动前核对候选提交、SDK 发行、目标和 SHA-256，再解压到专用目录。两个阶段从同一候选提交交接。CI 使用预先 Cook 的 Game Stage 和预先打包的 Mod。macOS 测试暂停。

本地与 CI 共用 `RunEditorTest.py` 和 `RunGameTest.py`。默认输入根为 `TestSuite/TestMods/Packages`，也可使用 `UMF_TEST_PACKAGING_ROOT` 指向以下布局。

~~~text
<release root>/
  Pak/
    Hosts/<UBT 平台>/<架构>/
      Stage/...
      AssetRegistry.bin
    PrebuiltMods/ModA-1.0.0.mod
    PrebuiltMods/ModB-1.0.0.mod
    PrebuiltMods/ModC-1.0.0.mod
    PrebuiltMods/Assets.json
~~~

- `Stage` 包含匹配目标架构的 Game 程序、Cook 产物和 `ModRuntimeRelease.json`。`AssetRegistry.bin` 与该基础发行匹配。共享准备阶段校验 Game 架构、发行身份与 Registry 哈希，随后将 Stage 复制到本轮测试的工作目录。
- `PrebuiltMods` 存放正式签名包，`Assets.json` 记录公开发行的整包 SHA-256。本地也可复用 `Mods/<夹具名>-1.0.0.mod`，同名 JSON 记录整包和源码夹具的 SHA-256。准备阶段校验身份、签名及载荷。缺少已登记的发行物或校验失败会报告明确错误。运行时解压、缓存及卸载用例使用私有目录。
- 生成新发行物时遵循生产 [发行、打包与加载流程](../../Docs/ModPackaging.zh-CN.md)。`Source` 保留测试 Mod 的源码与资产生成脚本。

## 验证范围

- Common 的 Packaging 用例通过受控节点验证生产提交、聚合、工具链发现及输入校验。覆盖完整目标集合、缺失目标、混合发行、非法归档条目、构建失败及中断重试。该层使用受控数据。
- Game 用例启动对应宿主的真实发行程序，验证实际加载、Hook、Event、卸载、宿主目标选择和缓存。Reliability 使用临时签名身份构造归档变体，核对缺少宿主目标时的错误及保留宿主目标时的实际加载结果。
- 当前发行缺少匹配的 IoStore Stage、作者 SDK 和额外内容及服务 Mod 包。Development Editor SDK 缺少 SDK 规划所需的 `AutomationTool.dll`。依赖这些输入的用例已从 TestSuite 移除。通用 Editor 契约测试和可独立编译的 SDK 消费者检查继续执行。
- Windows 和 Linux 的四个原生 Game 目标分别报告结果。干净作者环境的一键全平台打包、IoStore 实际加载和 macOS 加载没有运行验证。
