<!-- Copyright (c) 2026 Nelaric Contributors -->

English | [简体中文](Compatibility.zh-CN.md)

# Compatibility and limitations

[Documentation](README.md) · [Migration](Migration.md) · [Game release](Reference/Tools.md) · [Troubleshooting](Troubleshooting.md)

The [plugin descriptor](../UnrealPlugins/ModFramework/ModFramework.uplugin) marks this checkout as **1.0.0-beta.3.0**. If you are using a released build, switch to its [Git tag](https://github.com/Nelaric/UnrealModFramework/tags) in GitHub's branch selector and read that tag's README, docs, and SDK—both `main` and the online API site may reflect newer changes. Note that a version number in the descriptor alone does not mean a public release has been published.

## How to read the matrix

- **Official support** means an explicit commitment from the release or game publisher.
- **Targeted** means the codebase defines a build path for it.
- **Verified** requires recorded test results for that exact combination.
- **Experimental** applies only where labeled so by the publisher.
- **Unverified** covers combinations without recorded evidence.
- **Unsupported** means a known implementation limit.

CI entries below only indicate configured workflows.

## Engine and build hosts

| Environment | Status and requirements |
| --- | --- |
| UE 5.6.1 | Development and [CI baseline](../Scripts/CI/common.py). Match the author plugin's Editor platform, architecture, and BuildId. |
| Later UE versions | Planned project targets; rebuild and qualify each upgrade. Earlier engine versions are not supported here. |
| Windows x64, Linux x64, macOS ARM64 | Have both [host packaging definitions](../Scripts/CD/dependencies.py) and Editor CI jobs. Pick the matching host archive when published. |
| macOS x64 | Source toolchain and game target exist, with no dedicated prebuilt host in the current release packaging matrix. |
| Android and iOS/iPadOS | Game targets only—author on a matching desktop Editor, and cook iOS on a Mac. |

## Game targets

The exact `cookTarget` strings below come from the [target table](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModPackageTargets.inl) and [mobile entries](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModContentTargets.inl). The final column reflects [check.yml](../.github/workflows/check.yml); listing a row does not imply a passing build or device verification.

| Game | `cookTarget` | UE cook platform | Configured CI scope |
| --- | --- | --- | --- |
| Windows x64 | `Win64/x64` | `Windows` | Editor, Game |
| Linux x64 | `Linux/x64` | `Linux` | Editor, Game |
| macOS Intel | `Mac/x64` | `Mac` | No dedicated job |
| macOS Apple Silicon | `Mac/arm64` | `Mac` | Editor, Game |
| Android ARM64 | `Android/arm64` | `Android_ASTC` | Game |
| iOS / iPadOS ARM64 | `IOS/arm64` | `IOS` | Unsigned iOS build and cook |

Architectures outside this table—including Windows/Linux ARM64 game targets and iOS simulators—do not have a supported game package path. Compiler archive names or test fixture names do not widen this runtime matrix.

## Execution and content

| Combination | Contract or limitation |
| --- | --- |
| Editor / PIE | Mounting cooked Mods in an uncooked Editor requires Windows with **Allow Cooked Content in the Editor** turned on and a matching container backend. This restriction applies only to cooked content. |
| Development / Shipping | Release publication accepts verified Game link receipts for both configs. Qualify each staged game separately, including renderer, shutdown, platform rules, and logging. |
| Pure WASM | Ships one wasm32 payload with no `target` and no cooking. Needs a compatible game, API, and WASM backend; never falls back to guest native libraries. |
| Lua | Requires the optional `ModExtensions_Lua` plugin in the game and an SDK generated with that executor. Lua and WASM can share a package without a cook target when there are no UE assets. |
| Assets / Blueprint | Default SDKs cook for one platform and backend. An experimental portable SDK targets Windows and Linux x64 and macOS, Android and iOS ARM64 with compatible UE 5.6.1 hosts. Mac x64 retains fixed cooking. Both modes require the game’s SDK parent classes. |
| Mixed | All declared executors must be present. A mismatched cook target, incompatible portable contract or failed native build rejects the entire package before execution. |
| Pak / IoStore | Both modes need Pak support, and IoStore also needs an active IoStore backend (loose files alone in the Editor won't do). Mod containers must be unencrypted. |

## Portable content format

The SDK and the game use format **1** for portable content and every resource in it. The reader rejects any other version. During development the layout can change while the version stays at 1. Regenerate the SDK from the updated game and repackage portable Mods when the layout changes. The game rebuilds its local cache automatically.

The game build records source digests for each resource encoder, native package writer and container writer. The game checks those digests when loading a portable Mod. A change confined to the material encoder rebuilds affected materials, their packages and the final container while retaining unrelated resources such as animations. A change confined to the container writer reuses valid native packages. Players can keep their existing cache.

## Portable static meshes

Static mesh resources retain all LOD geometry, the asset's LOD group and its per-platform streaming limits. The game applies its existing UE mesh streaming setting and static mesh group rules to decide which detailed LODs to load on demand from Pak or IoStore. The coarsest LOD always stays resident. When streaming is disabled or the group does not support it, the game keeps every LOD resident.

Single-LOD meshes and meshes requiring CPU access or explicit residency always stay resident. Mod authors do not need to select a container or target device.

The SDK preserves SpeedTree wind on static meshes, including the branch and leaf curves, gust settings, wind options, branch anchor and maximum branch length. UE evaluates the wind in the game. Visible motion needs a wind source, a mesh with SpeedTree vertex data and a compatible material. Ordinary materials keep their original vertex behavior.

For opaque or masked textured surfaces, connect SpeedTree to World Position Offset. The portable host automatically cooks dedicated vertex shaders for static and instanced static meshes. Geometry Type, Wind Type and LOD Type accept their node settings, scalar constants or scalar parameters. Device and quality switches can select these inputs individually or choose between whole SpeedTree nodes. Accurate Wind Velocities uses the previous frame's wind for velocity calculations.

Mode defaults must be integer values. Geometry ranges from 0 to 4, wind from 0 to 6 and LOD from 0 to 1. Instance overrides are clamped to those ranges and truncated to integers.

Billboard Threshold accepts values from 0 to 1 and defaults to 0.9. A value of 1 disables facing-based culling. Each SpeedTree branch keeps its own threshold, even if an instance switches to billboard geometry at runtime. For both current and previous frame offsets, the host compares the horizontal components of the current view direction and vertex normal. This adds vertex work without creating a shader variant for each threshold. Mods supply only the threshold value.

Extra Bend WS accepts a uniform world-space vector, including a vector parameter on a material instance. A scalar applies to all three axes. A connected zero vector retains UE's extra bending path. A disconnected input disables it, even when another quality branch uses bending. This adds vertex work without creating more shader variants.

Skeletal mesh usage, per-vertex bending inputs and arbitrary world position offset graphs remain unsupported. Before Alpha to Coverage variants, the library adds 60 SpeedTree variants without virtual texturing or 240 with it. This increases host cook time and package size. Regenerate the SDK, cook the host and repackage portable textured materials together.

## Portable widgets and level sequences

When packaging portable content, the author SDK generates UE's precompiled playback data for UMG widget animations and level sequences on the migrated copies. Widget trees, tracks, animation bindings and subsequence references stay with their owning assets. The game plays them through UE's UMG and Sequencer systems and must include the required widget classes, track types and runtime modules.

Existing portable packages that lack precompiled data need repackaging with the updated SDK. Fixed-target Blueprint declaration rules are unchanged.

## Portable static vector fields

Portable packages preserve the grid, bounds, intensity and CPU access setting of each static vector field (VectorFieldStatic). The game uses the original half-precision samples in grid order to create a 3D texture for particle systems. When the asset enables CPU access, UE also builds the CPU sampling array for the current platform.

Before mounting, the game checks dimensions, data size, finite values, device support for 3D texture sampling and the memory budget. These checks also apply to cached packages. Loading needs no original `.fga` file. Mod authors need no platform or texture format settings.

## Portable fonts

Portable packages retain UE's font loading policy. Inline fonts load with the FontFace asset. For lazy and streamed faces, the game writes separate `.ufont` files into the Mod's Pak. IoStore games read the same files from their companion Pak. Lazy loading preserves Slate's preprocessed glyph data. Streaming reads the original font bytes directly. The game needs no access to the author's font directory.

The package directory and font face object name determine each filename, including faces nested inside a composite font. Packaging reports a conflict if two faces resolve to the same path. The game checks for missing external font data before mounting.

## Portable animation sequences

The SDK samples animation tracks at each target platform’s frame rate. Equivalent rates share a block. Constant translation, rotation and scale channels each need only one value. Ordinary curves retain their original keys and tangents. Additive sequences store their relative poses and curves at each rate. The game converts only the samples for its platform into native UE animation data.

If a clip ends between target frames, the compiler rounds the interval count to the nearest integer, rounding ties up and keeping at least one interval. It derives the effective sampling rate from the original duration so the first and last poses are both sampled. A clip spanning seven intervals at 30 fps, for example, spans 5.6 intervals at 24 fps. Using six intervals at 180/7 fps keeps the duration at 7/30 seconds.

Rates that already fit the clip stay unchanged. The original assets and author settings are preserved. When the sequence and the active UE device profile allow frame stripping, the game reduces the bone tracks at the selected platform rate. It keeps both endpoint poses, the clip duration and curve timing. The device profile controls whether clips with an odd number of intervals are eligible. The sequence can specify a different reduction factor per platform.

## Portable audio

Portable Mods store samples and the game builds playback data for the current device. Unedited SoundWave assets use PCM16. For edits such as fades or gain adjustments, the SDK stores the edited floating-point samples. The game downsamples when the device requires it, normalizes peaks above full scale, then converts to PCM16 for encoding. Cue positions and region lengths scale independently, as they do in UE.

SoundWave assets set to Opus or Project Defined retain their compression quality. Opus uses the library bundled with the engine when the game has registered its Opus decoder. Project Defined uses the game's default to select Opus, ADPCM or PCM. The game applies its platform quality modifier. Other project defaults and unavailable Opus decoders fall back to PCM, which can use more local storage.

Opus supports one to eight channels. The game preserves the playback rate, active frame count and encoder delay. Force Inline loads the entire wave with its asset. Streaming chunks contain complete packets and a native seek table. When the host permits inlining the first audio chunk, waves set to prime or retain on load can use a per-platform duration from the wave or its sound class. The game supplies the default duration and caps the chunk size.

The wave header records the sample representation (PCM16 or floating point), quality and streaming options. Authors do not need to install a codec or select a device.

## Portable skeletal meshes

The game checks two limits separately. Each LOD uses its explicit bone influence limit per vertex or inherits the game's default for the current platform. The game can only use weights present in the asset. It cannot restore influences removed at import.

A vertex can retain up to 12 influences on supported devices. Fixed buffers hold at most eight. UE 5.6.1 applies alternate skin weight profiles at a fixed stride, so an LOD with profiles uses the available eight- or four-influence layout. If the renderer supports only variable rows, the game rejects that LOD with a diagnostic.

Only vertices above the effective limit lose influences. The game keeps the strongest weights, breaks ties in source order and normalizes the result. This can change how joints deform. The same rules apply to base weights and alternate profiles. The game then fits each section to the bone limit per draw. It removes unused bones from oversized sections and splits draws in triangle order when needed. Shared vertices retain the fitted weights, attributes, cloth mappings, morph deltas and material overrides. Splitting can increase draw calls and vertex counts. A single triangle must still fit the draw limit across all profiles.

Resident and streamable meshes carry the same per-LOD influence settings.

When UE mesh streaming is enabled, the game uses the mesh's per-platform overrides, then the assigned LOD settings asset, then the game's renderer default. Detailed LODs can stream from Pak or IoStore. The coarsest LOD always stays resident. With streaming disabled, all LODs stay resident. Single-LOD meshes and meshes with explicit residency or per-poly collision also stay fully resident.

## Portable textures

Textures with multiple mip levels retain the full mip chain, texture group and signed LOD bias. The game selects the highest resolution using the active device's group settings, size limits and global bias. For example, a group bias of 3 and an asset bias of −2 drop one mip from a 1024×512 texture, leaving 512×256 as the top level. Virtual textures use their group's separate virtual texture limits.

When a texture inherits a group that disables mip generation, the game keeps just the highest resolution the device can use. An explicit asset setting takes precedence.

For streamable 2D arrays and volume textures, the game uses the device's streaming switches, texture group and minimum resident mip count to select high-resolution levels for on-demand loading. A request transfers one complete mip. Disabling streaming for a texture type keeps all selected levels resident. Textures in the UI group and assets marked Never Stream also stay resident.

Every array mip retains every layer. Reducing resolution cannot reduce the layer count, so the game reports an error if an array exceeds the device limit. Volume width, height and depth halve at each level down to one. The game chooses the highest resolution that fits in all three dimensions. Streaming requires power-of-two width and height for both types and power-of-two depth for volumes. The array layer count can be any supported value.

The archive carries the original mip pixels and the texture's compression intent. The game chooses a format supported by the active renderer. A high-quality color texture authored with UE's BC7 setting uses BC7 on compatible targets. For other targets the game chooses a supported alternative such as ASTC or ETC2, or keeps the pixels uncompressed when the block layout is unsuitable. No platform selection is needed in the author project.

Lossy encoders can produce slightly different colors from the native UE cook.

### IES light profiles and linear color curve atlases

Portable IES light profiles (TextureLightProfile) keep the angular samples, brightness and normalization multiplier. A profile with zero or negative brightness can still serve as a mask. Linear color curve atlases (CurveLinearColorAtlas) keep their square or rectangular dimensions and the order of the curve references, including duplicate references and empty rows. Atlas colors can include negative values and finite values above 1.

Both assets use one resident linear floating-point image without lower mips. Each channel uses 16 bits by default or 32 bits for an explicit HDR F32 setting. The game checks pixels, properties, row counts, device size limits and sampling formats before mounting. It needs no original IES file or runtime curve rasterization. See the material expression section below for sampling support.

### UDIM virtual textures

For single-layer 2D virtual textures, the SDK preserves occupied UDIM cells and their individual resolutions. Blocks must have power-of-two dimensions and a common aspect ratio after processing. Smaller blocks enter the page table at their native mip. Missing cells have no pages at these levels. The game clamps tile borders to each block. The SDK combines the smaller mips into a shared image, filling gaps with zeroes.

The game selects the mip range using the size of the logical canvas and its device profile. On a target without virtual texturing, UE uses the first source block as an ordinary 2D texture. The SDK preserves its original resolution even when a virtual page needs a larger image. The material uses the corresponding ordinary or virtual sampler on that device.

A texture can contain up to 4,096 blocks and 4,096 virtual tiles per axis. The padded image used to filter shared mips must fit within 16,384 texels on each axis. The decompressed source, portable resource and native texture each have a 1 GiB limit. Invalid layouts fail packaging or loading before the texture is mounted.

## Portable material expressions

When a game developer enables portable Mods, the host cooks the plugin's material templates for each target platform. Authors continue using UE material nodes and instances. The SDK can reuse an imported host shader or describe a surface with a graph. The game needs the cooked template that matches the surface. Direct bindings, numeric expressions and texture switches share one layout. Fixed-target SDKs do not use this library.

On a portable host that cooks virtual textures, UE generates shader variants for the plugin's textured materials during the normal cook. Base color, emissive, tangent-space normal, packed ORM and opacity maps can independently use ordinary or virtual samplers. Each virtual input has a separate page table so maps can use different tile sizes and borders. The extra shaders can increase cook time and game package size.

Virtual samples use the same coordinate controls as ordinary texture samples. Single-block textures need wrap addressing on both axes. UE applies wrap automatically to UDIMs. A device without virtual texturing selects the ordinary shader and the matching ordinary texture data. If a required cooked shader is missing or has incompatible bindings, the game rejects the Mod before mounting.

| Material | Supported inputs |
| --- | --- |
| Default lit | Base color and emission can each use an sRGB texture with its own tint. Roughness accepts a scalar expression. Opaque and masked surfaces can be single-sided or two-sided. |
| Normal and ORM maps | Default lit surfaces accept a tangent-space normal, a packed ORM map sampled as Masks, or both. Connect R to ambient occlusion, G to roughness and B to metallic. G also accepts a numeric multiplier. |
| Unlit | A color sample with an optional multiplied tint drives emissive color. Opaque, masked, translucent and additive blends are supported. Transparent surfaces can render before or after depth of field. |
| Particles | Translucent and additive materials can multiply sample RGB by Particle Color RGB and use Particle Color A in opacity. The library includes Niagara sprite, ribbon and mesh particle usage. |
| User interface | Single-sided translucent and masked UI materials can use color and alpha from a 2D sample. |

These samples use the asset sampler and default to UV0. The SDK follows Texture Coordinate nodes, ordinary reroutes and named reroutes. Transparent surfaces can multiply opacity by sample alpha. The game resolves base color, emission, normal, ORM and mask textures by role and preserves global instance parameter names even when the two texture arrays have different orders.

For textured lit, unlit and UI materials, Opacity Mask can use a uniform scalar or a channel from one texture. The source can be the untinted base color or emissive sample, the packed ORM sample or a separate linear 2D texture using UE's Masks sampler. Select a channel directly or with Component Mask. You can add or subtract channels, invert a mask with OneMinus, multiply by a uniform scalar, divide by a nonzero constant or use Lerp with a uniform scalar alpha. For example, connecting `(1 - Color.A) * Strength` lets an instance change coverage independently of tint and roughness. Device and quality switches can also select the mask.

For example, use the alpha of an ORM sample for leaf coverage while its RGB channels drive lighting. The SDK reuses a base color, emissive or ORM sample when the texture, parameter and UVs match in every branch. An independent mask can have its own texture parameter, UVs, scrolling and quality settings. A branch can switch between a regular mask and a virtual one. The game selects a regular sampler on devices without virtual texturing.

An independent mask adds one texture read. Excluding Alpha to Coverage, it adds 74 generated variants without virtual texturing or 678 with it, increasing cook time and package size. These counts include combinations with SpeedTree and emissive maps. Products of sampled channels, combining different textures in one mask and switching between source roles remain unsupported.

Masked surfaces and UI materials preserve the base material's Opacity Mask Clip Value from 0 through 1. The default is 0.3333. At a threshold of 0.5, a mask of 0.49 discards the pixel and 0.5 keeps it. The SDK stores the original value. The host matches UE 5.6's five-decimal shader literal and the target's comparison precision. Rounding in nested expressions can affect pixels very close to the threshold.

Each textured variant handles all thresholds. The host also cooks three variants for solid unlit masks. Constant material instances can override Opacity Mask Clip Value on masked materials, including UI masks.

For surface materials in the portable library, an instance can turn Two Sided on or off. This works with opaque, masked, translucent and additive surfaces. A child inherits the nearest override of each property independently. For example, a leaf instance can enable Two Sided and its child can change only the threshold to 0.6. The child keeps both visible faces, the original texture bindings and its scalar and vector parameters.

An instance can also override Blend Mode when the library has a matching shader with the same inputs. Opaque and Masked can switch in both directions on textured surfaces, solid unlit surfaces and solid UI materials. The opaque shader skips mask sampling and clipping. Its descendants can restore the original mask, including a separate texture, channel selection, UVs and clip threshold. An unconnected mask defaults to full coverage.

Unlit surface instances can switch between Opaque, Masked, Translucent and Additive when both shader layouts support the material's mesh usage. Opacity and Opacity Mask keep separate inputs. For example, a leaf can use a mask texture for its cutout and a scalar parameter to fade a translucent instance. Opacity defaults to one and can multiply the alpha of either color sample by a scalar expression. The transparent version keeps the original depth of field pass.

Solid UI materials support Opaque, Masked and Translucent. Textured UI materials can switch between Masked and Translucent when opacity uses the color sample's alpha. Lit materials and SpeedTree retain the Opaque and Masked pair. Particle inputs remain limited to Translucent and Additive.

Surface instances can override Shading Model between Default Lit and Unlit when both layouts are available. Default Lit evaluates Base Color, Roughness and Emissive Color together. Unlit shows Emissive Color. Switching back restores the original base color and roughness. For example, a sign can have a painted base and a glowing logo. Both surfaces show the logo, while only the lit version shows the painted base.

Base Color and Emissive Color can have separate numeric expressions, texture parameters, UVs and quality branches. For example, a sign can use UV0 for the paint and pan the glowing pattern on UV1. The host reuses one sample when both inputs share it on every branch. Two named parameters can share a default texture and still accept independent instance overrides.

Default Lit can use five maps together for base color, normal, ORM, opacity mask and emission. An unlit instance keeps both color samples only when it also reads the base map for opacity or coverage. Switching back to Default Lit restores the original texture bindings and UVs.

Lit shaders with normal or ORM maps can use emission but cannot switch to Unlit. Solid Default Lit supports opaque blending only. UI, particle inputs and shading models driven by expressions cannot override Shading Model.

The host cook adds two generated solid lit variants for emission, one for each culling mode. A disconnected emission input defaults to black. With virtual texturing disabled, independent emission maps add 120 variants for desktop deferred rendering or 192 for mobile or forward rendering. With virtual texturing enabled, the corresponding increases are 936 and 1,608. These counts include combinations with independent masks, SpeedTree and Alpha to Coverage.

The base material and the entire parent chain must belong to the same Mod. Two Sided is unavailable for UI. These permutations do not support additional base property, static switch or material layer overrides.

Masked surface materials preserve UE's Alpha to Coverage setting. On mobile and forward renderers with multisample anti-aliasing (MSAA), partially covered pixels can retain only some samples. For example, this can soften the edges of leaves. The mobile base pass uses UE's four alpha levels. Desktop forward rendering uses the eight coverage steps shared by its color, depth and velocity passes. At a threshold of 1, a mask of exactly 1 has zero multisample coverage. Without MSAA the ordinary clip test keeps equality. Desktop deferred rendering uses ordinary clipping. Alpha to Coverage is unavailable on UI materials.

The host selects the variants automatically. A mobile or forward target adds 154 coverage variants without virtual texturing or 1,034 with it, increasing cook time and package size. These counts include combinations with SpeedTree, independent masks and emissive maps. A desktop deferred-only cook adds no coverage variants. Regenerate the SDK, cook the host and repackage portable materials together.

Base color, emissive, normal, ORM and independent opacity maps can each select a UV channel. Surface and particle shaders support UV0 through UV3. UI shaders support UV0 and UV1, the pair available to Slate font shaders. The mesh or renderer supplies the coordinates. An unconnected Texture Sample or Panner uses its Const Coordinate. With a Texture Coordinate node, Un Mirror U and Un Mirror V use UE's tangent handedness before tiling. Quality and renderer switches can change the channel and mirror flags together.

Each sample has its own tiling and offset. For example, multiplying UV0 by (2, 1) and adding (0.25, 0) repeats the texture twice horizontally and shifts it by a quarter of its width. The SDK preserves the order of operations, including negative scales and the U and V Tiling settings. Supported arithmetic includes addition, subtraction, multiplication by a uniform scalar or pair, and division by a nonzero constant. Material instances can override scale and offset parameters. Alpha used for translucent or additive opacity must use the color sample's coordinates. The three packed ORM channels must also agree on their coordinates.

When Panner has no Time input, it follows game time. Connect a Time node with Ignore Pause to keep scrolling during a pause. A positive period wraps the clock before Panner multiplies it by speed. A period override of zero stops the clock. The Time input also accepts a supported scalar expression. Each sample has independent horizontal and vertical speeds. Switching to a stationary branch clears the velocity.

Fractional Part takes the fractional part of the displacement before any subsequent scaling, division or subtraction. For example, with a two-second period and a horizontal speed of −0.5, the displacement at 2.5 seconds is −0.25. Fractional Part turns it into 0.75. Multiplying the Panner output by two doubles both the base coordinates and this displacement, giving a horizontal offset of 1.5.

One sample can add or subtract coordinates from different UV channels and combine raw and unmirrored axes. For example, Lerp between UV0 and UV1 with a scalar instance parameter moves the sampling position from one set to the other. Lerp also accepts a uniform two-component alpha for independent U and V weights. Values outside zero to one extrapolate. The shader combines coordinates before fetching the texture once. The result can differ from blending the two sampled colors.

Each base color, emissive, normal, ORM or independent opacity sample can combine two clock-driven Panners. Chain them, add or subtract their results, or blend them with Lerp. Each keeps its own speed, period, pause behavior and Fractional Part setting. For example, with one Panner on game time and one on real time, pausing the game freezes only the first displacement. A stopped clock or an explicit scalar phase does not use either clock slot. Switching to a branch with fewer Panners clears any unused motion.

A third clock-driven pan in one sample, a varying Lerp alpha and products of two varying coordinates remain unsupported. The portable cook generates one additional ordinary shader per textured recipe. Virtual and atlas variants also carry these controls for samples that use mesh coordinates. Curve atlas lookups keep their own time and row inputs. These generated UV shaders use full precision for material expressions to preserve the clock before wrapping on mobile. The extra shaders increase cook time and package size. Additional interpolators, uniform vectors and arithmetic can increase GPU cost. The portable format stays at version 1. Regenerate the SDK, cook the host and repackage portable textured materials together.

Material functions can call other functions, expose several outputs and use preview defaults. The SDK tracks the inputs of each call separately. A connected texture object supplies the texture and sampler type. The SDK removes overridden defaults from the runtime binding table while keeping any texture still used by another call.

Feature Level Switch, Quality Switch and Shading Path Switch keep their choices until the game builds the material. Forward rendering takes precedence. Otherwise ES3.1 uses the mobile input and SM5 and SM6 use the deferred input. An unconnected option uses the default.

Virtual Texture Feature Switch requires both inputs. UE selects Yes when the target enables virtual texturing and No otherwise. All four switches can select numeric expressions, samples or texture objects, including inside material functions. For example, a Quality Switch can select an ordinary color texture at low quality and a virtual texture at high quality. The game selects the corresponding cooked shader for each quality level.

Curve Atlas Row Parameter can supply color from a linear color curve atlas. The SDK finds the initial row from the curve reference. Material instances can override the row parameter. The time input accepts a supported scalar expression and defaults to zero when disconnected. The game uses the selected atlas height to sample the center of the row in linear color with clamp addressing. Tint and opacity can vary independently. Sampled alpha must follow the same selection as color, including the row and time inputs.

A switch can select different atlases, different rows or time expressions in one atlas, or an ordinary or virtual color sample. For example, a Quality Switch can use a small atlas on Low and a larger atlas on High. Calls to the same material function share the global row parameter and can each supply a different time. All reads of one atlas share one entry in the material's texture cache.

Portable hosts automatically cook atlas shaders even when virtual texturing is disabled. This increases cook time and package size. An atlas can be combined with normal and ORM maps. An atlas supplying base color can also be paired with an ordinary or virtual emission texture. Each branch can use one atlas sample. Custom primitive row data and per-pixel time inputs still require an equivalent host implementation.

Base color, emissive, normal, ORM and independent opacity maps can each select a different texture or global texture parameter per branch. Two parameters can share a default texture and still accept separate instance overrides. Each branch must use the same sampler roles and particle channels. For translucent and additive materials, sampled alpha must follow the same base color or emissive sample across branches, including its parameter and UVs. All three ORM channels must select the same packed texture. Numeric tint, opacity and the roughness multiplier can vary independently.

Numeric expressions support vector math, component selection, interpolation, desaturation, constant bias and scale, step, smooth step and inverse interpolation. Power accepts fixed exponents from 0 through 8 in increments of 0.5. Remainder needs a fixed divisor. Division and remainder require a divisor of magnitude at least 0.0001. Instance values must keep square root inputs nonnegative. The SDK recognizes the engine function's scalar smoothstep call. General custom HLSL, other UV transforms and unsupported rendering settings still require equivalent host shaders.

## Portable Niagara

The author SDK uses Niagara's save hooks for VM scripts, data interfaces, object references and rapid iteration parameters. Bindings use the variable name, type and native store location. Multiple references can resolve to one interface instance. Large world coordinate parameters can use UE's simulation-space bindings.

A portable host with Niagara installed includes common renderer materials and selects up to 64 shared systems tagged with GPU emitters from mounted engine and Niagara content. This does not enable additional plugins. GPU scripts prefer existing same-name templates. For a renamed system or emitter, the SDK can match compilation identity, dependencies and bindings against an equivalent installed script. Each GPU resource records the host and local paths separately.

The game loads only matching cooked compute programs. Missing shaders, incompatible interfaces or insufficient device capabilities produce an error. GPU emitters retain their simulation target.

## Version relationships

1. **Framework** — Keep host tools, runtime, generator templates, and SDK on compatible revisions. Format versions evolve independently (currently [UMFMOD v1](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Public/ModPackageFormat.h), WASM protocol v1, extension declarations v3, and packaging requests v0).
2. **Game** — The installed project, host metadata, and Mod package must agree on `gameProjectId`. Set a persistent `ProjectID` (otherwise it falls back to the lowercased project name; a missing or invalid project version can fall back to the SDK version). Published release metadata takes its version from the release registry directory.
3. **SDK** — By default, `baseReleaseVersion` and `sdkVersion` must match exactly. Publishers can configure version ranges for those two checks, though game ID and operation signatures still have to match. Cooked packages also match platform, architecture, cook platform, UE version down to patch, and content backend. See [ModArchiveRelease.cpp](../UnrealPlugins/ModFramework/Source/Runtime/ModHost/ModLoader/Private/ModArchiveRelease.cpp).
4. **Mod** — Keep the GUID stable and bump the version on every changed release. Dependency ranges use an inclusive minimum and exclusive upper bound. Multiplayer and saves identify each Mod by GUID. Peers must also agree on the base game version, base registry digest, contracts and gameplay plan. Migrate saved data by block version when its schema changes.
