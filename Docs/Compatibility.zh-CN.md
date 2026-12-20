<!-- Copyright (c) 2026 Nelaric Contributors -->

[English](Compatibility.md) | 简体中文

# 兼容性与限制

[文档首页](README.zh-CN.md) · [迁移](Migration.zh-CN.md) · [游戏发行](Reference/Tools.zh-CN.md) · [故障排查](Troubleshooting.zh-CN.md)

[插件描述文件](../UnrealPlugins/ModFramework/ModFramework.uplugin)把当前代码标为 **1.0.0-beta.1**。如果用的是已发布版本，请在 GitHub 分支选择器里切到对应发行版的 [Git 标签](https://github.com/Nelaric/UnrealModFramework/tags)，查阅该标签下的 README、文档和 SDK——在线 API 站点和 `main` 分支可能包含更新的改动。另外，描述文件里的版本号本身不代表已经公开发布。

## 如何理解矩阵

- **官方支持**：以对应发行版或游戏方的明确承诺为准。
- **目标支持**：实现里已经定义了该构建路径。
- **已验证**：对应确切组合已有实际测试结果记录。
- **实验性**：仅在发布方明确标注时适用。
- **未验证**：缺少结果记录的组合。
- **不支持**：已知的实现限制。

表中列出的 CI 作业仅反映当前工作流配置。

## 引擎与开发宿主

| 环境 | 状态与要求 |
| --- | --- |
| UE 5.6.1 | 当前开发与 [CI 基线](../Scripts/CI/common.py)。作者插件必须匹配 Editor 的平台、架构和 BuildId。 |
| 更高 UE 版本 | 属于后续支持目标，升级后需逐版重编并验收；这里不承诺更早引擎版本的支持。 |
| Windows x64、Linux x64、macOS ARM64 | 已有[宿主打包定义](../Scripts/CD/dependencies.py)和 Editor CI 作业；发布时按宿主机选对应压缩包。 |
| macOS x64 | 有源码工具链和游戏目标，但当前发行打包矩阵里没有单独预构建宿主包。 |
| Android 与 iOS/iPadOS | 仅作游戏运行目标——在匹配的桌面编辑器里制作，iOS 必须在 Mac 上 Cook。 |

## 游戏目标

下表中的 `cookTarget` 字面值取自[目标表](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModPackageTargets.inl)与[移动端条目](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModContentTargets.inl)，最后一列对应 [check.yml](../.github/workflows/check.yml)。列出某一行并不代表已经通过构建或真机验收。

| 游戏目标 | `cookTarget` | UE Cook 平台 | CI 已配置范围 |
| --- | --- | --- | --- |
| Windows x64 | `Win64/x64` | `Windows` | Editor, Game |
| Linux x64 | `Linux/x64` | `Linux` | Editor, Game |
| macOS Intel | `Mac/x64` | `Mac` | 无独立作业 |
| macOS Apple Silicon | `Mac/arm64` | `Mac` | Editor, Game |
| Android ARM64 | `Android/arm64` | `Android_ASTC` | Game |
| iOS / iPadOS ARM64 | `IOS/arm64` | `IOS` | iOS 未签名构建和 Cook |

表外的架构（包括 Windows/Linux ARM64 游戏目标以及 iOS 模拟器）目前不在游戏包支持路径内。编译器压缩包名或测试夹具名不会扩大这份运行时矩阵。

## 执行与内容

| 组合 | 契约或限制 |
| --- | --- |
| Editor / PIE | 在未 Cook 的 Editor 里挂载 Cooked Mod，需要 Windows 环境、开启 **Allow Cooked Content in the Editor** 并匹配容器后端；此限制只针对 Cooked 内容。 |
| Development / Shipping | 发行工具接受这两种配置下通过验证的 Game 链接回执。每个暂存游戏都要单独验收渲染、退出、平台规则和日志可用性。 |
| 纯 WASM | 一份 wasm32 载荷，无 `target`、无需 Cook；要求兼容的游戏、API 和 WASM 后端，不会回退到客体原生库。 |
| Lua | 游戏须启用可选插件 `ModExtensions_Lua`，且生成 SDK 时也启用该执行器。Lua 和 WASM 可以同包发布，没有 UE 资产就无需 Cook。 |
| 资产 / 蓝图 | 默认 SDK 使用单平台 Cook。实验性的可移植包面向兼容 UE 5.6.1 宿主的 Windows 和 Linux x64，以及 macOS、Android、iOS ARM64。Mac x64 保留固定 Cook。两种方式都要求游戏具备蓝图需要的 SDK 父类。 |
| 混合 | 游戏必须具备全部声明的执行器。Cook 目标不符、可移植契约不兼容或本地资源构建失败都会在程序执行前拒绝整包。 |
| Pak / IoStore | 两种模式都需要 Pak 支持，IoStore 还必须开启实际 IoStore 后端（仅靠 Editor 松散文件不够）。Mod 容器不可加密。 |

## 跨平台静态网格

第 2 版静态网格资源保留完整的 LOD 几何、资产的 LOD 分组和各平台的流送层数设置。游戏沿用 UE 的网格流送开关和静态网格分组规则，按当前设备决定哪些高精度 LOD 可从 Pak 或 IoStore 按需读取。最低精度的 LOD 始终常驻。游戏禁用流送或分组不支持流送时，所有层级都常驻内存。

第 1 版资源仍按原有常驻方式加载。单层网格、要求 CPU 访问或明确要求常驻的资产继续使用第 1 版。Mod 作者无需指定容器或目标设备。

## 跨平台动画序列

第 3 版动画资源按各平台已有的目标帧率采样。相同帧率共用一组轨道，恒定的位置、旋转或缩放通道只保存一个值。普通曲线保留原有关键帧与切线，叠加动画按对应帧率保存相对姿态和曲线。游戏只把当前平台需要的采样转换成 UE 原生动画数据。

如果按目标帧率采样时片尾落在两帧之间，打包器会把采样间隔数取到最近的整数，正好半帧时向上取整。再用原始片长换算实际采样率，保留首尾姿态。很短的片段也至少有一个采样间隔。例如，源动画包含 7 个间隔、每秒 30 帧，按每秒 24 帧采样会得到 5.6 个间隔。打包器采用 6 个间隔和每秒 180/7 帧，片长仍为 7/30 秒。

已经精确对齐的目标保留原帧率，源资产与作者设置保持不变。第 2 版公共采样网格仍可读取，编译器也可在该格式更适合资源大小或布局时继续使用它。Mod 作者无需选择平台。

## 跨平台音频

未应用波形编辑的 SoundWave 仍使用第 1 版资源保存 PCM16 样本。若作者在 UE 中添加了淡入、淡出或响度调整等处理，SDK 会用第 2 版资源保存编辑后的浮点样本。游戏先按设备需要降低采样率，再对超过满幅的信号做归一化，最后转换为 PCM16 并编码。提示点的位置和区间长度分别按 UE 的规则换算。

第 2 版每个样本占 4 字节，需要支持该版本的游戏。旧包仍能读取，已经量化的样本保留原有精度。两种版本均沿用游戏的音频设置，Mod 作者无需选择设备或编码参数。

## 跨平台骨骼网格

第 2 版资源保留全部 LOD。游戏启用 UE 网格流送时，先采用网格自身的分平台设置，再看关联的 LOD 设置资产，两者都未覆盖时采用游戏的渲染器默认值。高精度 LOD 可从 Pak 或 IoStore 按需读取，至少保留最粗一级常驻。关闭流送时所有层级都常驻。只有一级 LOD、要求常驻或使用逐多边形碰撞的网格继续使用全部常驻的第 1 版格式。

游戏按当前渲染设备的单次绘制骨骼上限处理每级 LOD。符合上限的分段保留原布局。超限时，游戏先去掉该段未使用的骨骼，再按三角形顺序拆分，并保留跨段顶点的蒙皮权重、备用权重配置、顶点属性、布料映射、变形目标和材质覆盖。原有第 1 版骨骼网格资源可直接使用。

每个分段需要容纳基础权重和所有备用配置引用的骨骼。如果单个三角形所需的骨骼仍超过设备上限，游戏会拒绝加载并报告原因。分段可能增加绘制次数和顶点数。此处理不会降低单个顶点的骨骼影响数。

## 跨平台纹理

多级 Mip 纹理使用第 5 版资源，保存完整的层级、纹理组和带正负号的 LOD 偏移。游戏根据当前设备的纹理组、尺寸上下限和全局偏移选择最高分辨率。例如，1024×512 的纹理在组偏移为 3、资产偏移为 −2 时，合计只舍弃最高一级，保留 512×256 及以下层级。虚拟纹理使用组内单独的虚拟纹理限制。

继承纹理组设置的资产会遵守设备禁用 Mip 的规则，显式指定的 Mip 设置仍以资产为准。第 1 至 4 版资源沿用原有的层级选择方式。新旧版本都无需作者指定设备。

归档保存各级 Mip 的原始像素和纹理的压缩意图，游戏根据当前渲染设备选择格式。使用 UE 原有 BC7 设置的高质量颜色纹理，会在支持的设备上使用 BC7。其他设备可选用 ASTC 或 ETC2 等受支持的格式，尺寸不适合块压缩时可保留未压缩像素。作者无需为此选择目标平台。

高质量颜色纹理的常驻 Mip 和虚拟纹理图块使用第 3 版纹理资源，可流送的 Mip 使用第 4 版。游戏仍可读取第 1、2 版资源。不同有损编码器生成的颜色与 UE 原生 Cook 可能略有差异。

## 跨平台材质表达式

实验性 SDK 使用游戏已 Cook 的着色器，支持部分表面材质图。单面不透明材质可用数值表达式控制默认光照材质的基础颜色和粗糙度，或无光照材质的自发光颜色。材质实例可覆盖标量和向量参数。不透明的无光照材质还可以直接用 UV0 采样颜色贴图。

双面无光照材质若使用叠加混合并在景深前渲染，可将一张颜色贴图的 UV0 采样结果直接连接到自发光颜色，也可以先乘以数值表达式来调色。不透明度可以使用独立的标量表达式。例如，一个材质实例可以更换贴图、颜色和亮度，另一个只改变不透明度。这类新表达式需要第 11 版材质资源，原有的简单调色仍沿用第 8 版。

[表面材质编译器](../UnrealPlugins/ModFramework/Tools/Source/SDK/Templates/DevelopmentEditor/Private/Packaging/ModContentCompiler/Material/ModSurfaceCompiler.cpp)支持长度、距离、归一化、三分量叉积、取整、标量正弦、余弦、反正切、取余和平方根。取余的除数必须固定，绝对值至少为 0.0001。实例覆盖参数后，平方根的输入仍须保证非负。例如，`SquareRoot(Abs(x))` 在 `x` 为负时也满足这一条件。不透明材质使用这些运算时，游戏需要能读取第 10 版材质资源，外层归档仍为 UMFMOD v1。

## 版本之间的关系

1. **框架**：宿主工具、运行时、生成模板和 SDK 须保持在兼容修订上。各协议版本号独立演进，当前为 [UMFMOD v1](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModPackageFormat.h)、WASM 协议 v1、扩展声明 v3、打包请求 v0。
2. **游戏**：已安装工程、宿主元数据和 Mod 包的 `gameProjectId` 必须一致。请设置持久 `ProjectID`（无效时会回退为小写工程名，工程版本缺失或无效时可能回退为 SDK 版本）。已发布的发行元数据以发行注册表的版本目录为准。
3. **SDK**：默认要求 `baseReleaseVersion` 和 `sdkVersion` 精确一致；发行方可以改用版本范围，但游戏 ID 和操作签名仍须匹配。Cooked 包还要额外核对平台、架构、Cook 平台、精确到补丁号的 UE 版本以及后端。见[加载器判定](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Private/ModArchiveRelease.cpp)。
4. **Mod** 的 GUID 保持不变，有改动就升版本号。依赖区间采用左闭右开（含下界、不含上界）。联机和读档按 GUID 识别 Mod。联机双方还要有一致的游戏基础版本、基础注册表摘要、契约和玩法计划。存档数据格式变化时按数据块版本迁移。
