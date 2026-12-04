<!-- Copyright (c) 2026 Nelaric Contributors -->

# TestSuite 测试 Mod

Game 用例通过统一夹具提供器按 Mod 名称取得包。生命周期、依赖、权限、API、Hook、Event、Service、内容与 World Patch 用例使用公开加载接口并检查行为。它们无需了解目标矩阵、归档布局、签名或缓存命名。

| 夹具 | 运行时行为 |
| --- | --- |
| ModA | Pre Hook 修改输入，宿主 Actor 从 100 变为 120，原函数执行一次。 |
| ModB | 两个 World 独立接收 Event，停止第一个 World 后，只有第二个 World 接收后续事件。验证两个会话各关闭一次。 |
| ModC | 验证 Hook 权限拒绝、授予后成功注册、Post 错误传播以及原函数提交保留。 |
| Provider、Consumer | 加载生命周期蓝图，按照依赖次序注册及绑定服务。验证服务 Actor 从 100 变为 113，独立宿主 API 接收者变为 107。 |
| Catalog、Overlay、Rival | 提供、替换和禁用逻辑内容。测试优先级、冲突处理和回退。 |
| Patch、DependentPatch、BrokenPatch | 验证 Actor、组件和数据 Patch 的应用、撤销、重激活、依赖拒绝与失败回滚。 |
| ContentOnly | 纯内容数据资产。检查 Pak 和 IoStore 的发布，IoStore Game 实际加载资产。 |

## 真实发布输入

使用生产 [发行、打包与加载流程](../../Docs/ModPackaging.zh-CN.md) 部署 TestSuite 测试发行。对每个后端，从本次候选源码生成匹配的宿主 SDK，并使用 Worker 的 prepare 在授权节点构建 Development Game 和基础 Cook。发布服务使用单独的测试签名身份。原生夹具使用 Pak，纯内容夹具也在 IoStore 上发布和验证。

使用下列目录作为测试输入。默认根为 TestSuite/TestMods/Packages，也可通过 UMF_TEST_PACKAGING_ROOT 指向同一批发行的目录。CI 和本地均使用 RunEditorTest.py 与 RunGameTest.py。

~~~text
<release root>/
  Pak/                              # IoStore 使用相同的目录
    Author/
      TestSuite.uproject
      Binaries/...
      Plugins/...
    Hosts/<UBT 平台>/<架构>/
      Stage/...
      AssetRegistry.bin
    Mods/<夹具名>-1.0.0.mod
    PrebuiltMods/<夹具名>-1.0.0.mod
    PrebuiltMods/Assets.json
~~~

- Author 为当前发布的标准作者项目，包含已构建的 Editor 宿主测试类型和发布的两个 SDK 插件。使用独立的干净作者机器提供该项目和匹配的 UE Editor、系统 OpenSSH 与服务访问身份。不要在模板中安装测试 Mod 插件或预生成的资产。夹具提供器复制工程，安装源码夹具并运行 AuthorAssets.py，随后把一次打包任务交给正式 ModPackage Commandlet。ModA、ModB、ModC 仅带 Native 目录中的源码，由发行节点编译。
- Hosts 中的 Stage 保留 Worker 生成的可运行 Game、Cook 产物和 ModRuntimeRelease.json。AssetRegistry.bin 来自同一基础发行。测试核对二进制架构、发行字段和 Registry 摘要，并运行该发行随附的 Game。Game 可执行文件与 Cook 中启用的 SDK 模块来自同一次发行构建。缓存及安装目录放在测试进程的私有用户目录。
- Mods 是可选的实物缓存。每个 Mod 使用同一个完整签名包，文件名不带平台或架构。同名 JSON 记录源夹具和整包的摘要。提供器核对这两项证据，并按索引逐项校验实际载荷。缺少包时，提供器按需调用作者入口。每个测试运行共享成功完成的发布物，失败准备被记录并只影响依赖它的用例。可选的 UMF_TEST_PACKAGING_RESULTS 将已核对的真实产物置于同样的后端和 Mods 路径，供相应目标机复用。已有同名文件时要求全包摘要一致。
- Development CI 的 Editor 从 UMFCITestMod 的固定公开 Release 下载并校验对应目标的 Pak Stage、基础 Registry 及 ModA、ModB、ModC，同时收集可用的作者工程、IoStore Stage 和原生 Editor SDK 生成记录。Editor 在早期元数据之外发布独立的测试输入产物，正式 Game 在运行用例前核对候选提交、SDK 发行、目标和 SHA-256。引擎工具通过已固定的 UMFCI SDK 提供。PrebuiltMods 供加载用例复用，作者打包用例使用真实作者项目。macOS 暂停期间，按 Windows 和 Linux 四个原生目标分别记录加载结果。

## 用例分层

- Common 中的 Packaging 用例使用受控工作节点和独立临时签名身份，执行生产提交、服务聚合、工具链发现及工作节点输入校验。覆盖完整矩阵、各目标缺失、混合发行、错误归档条目、目标构建失败、传输中断和重试。受控节点返回小型字节夹具，不运行 UE Cook 或编译。
- Editor 中的 Packaging 用例在无目标工具链的作者环境执行真实的一次打包，从服务接收新的完整包，检查全部目标、发行身份、包签名及各原生输出的格式、架构和导出入口。普通缓存不参与这些用例。
- Game 中的 Packaging 用例将真实包交给当前 Game，验证实际 Hook 或资产加载、仅提取宿主产物和有效缓存复用。Reliability 的 Packages 用例使用临时测试密钥，在私有 Game 副本中检验归档变体。缺少当前平台或架构的变体必须返回明确的宿主诊断。保留精确宿主目标的变体验证实际 Hook 和缓存提取。发行服务用例继续要求所选发布类型具备完整目标集合。
- 失效的单目标 Cook Receipt 和手工 CMake 构建流程已移除。归档版本拒绝用例使用不受支持的版本字段。Mod 的扩展清单版本独立于归档版本。
- Editor 在交接中记录缺失的输入及原因。TestSuite 将依赖这些输入的用例记为 Cancelled，并在总数和 CI 汇总中单独列出。产物校验错误、准备失败和实际用例失败继续计入错误。逻辑用例、签名检查和每个原生宿主的运行分别记录。

替换打包机制时，更新 PackagingInputs 提供器、PackagingV5、PackagingServiceCases、PackagingWorkerCases、PackagingAuthorCases、PackagingArchiveCases 及相关实现用例。通用用例继续通过同一夹具和 UE Automation 执行接口观察公开行为。
