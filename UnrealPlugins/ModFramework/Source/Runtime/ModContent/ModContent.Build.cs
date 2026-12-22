// Copyright (c) 2026 Nelaric Contributors
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using UnrealBuildTool;

/// <summary>Portable content formats, resource builders, cache and native package writers.</summary>
public class ModContent : ModuleRules
{
	public ModContent(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(
			new[] { "Core", "CoreUObject", "Engine", "AssetRegistry", "Json", "Projects" }
		);
		PrivateDependencyModuleNames.AddRange(
			new[]
			{
				"RHI",
				"RenderCore",
				"ImageCore",
				"PhysicsCore",
				"Chaos",
				"AudioPlatformConfiguration",
				"AudioExtensions",
				"libOpus",
				"PakFile",
			}
		);
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PublicSystemLibraries.Add("Crypt32.lib");
		}

		// Keep the same include paths for the format shared with the author SDK and for host consumers.
		foreach (string area in new[] { "Format", "Builder", "Cache", "Writer" })
		{
			PublicIncludePaths.Add(Path.Combine(ModuleDirectory, "Public", area));
			PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private", area));
		}
		DefineEncoders(Target);
		DefineWriters(Target);
	}

	private void DefineEncoders(ReadOnlyTargetRules Target)
	{
		const string Bulk = "Private/Builder/ModExternalBulk";
		const string Shaders = "Private/Builder/ModShaderPrograms.cpp";
		var inputs = new ModContentBuildInputs(
			this,
			Target,
			"ModContent.Build.cs",
			"Public/Builder",
			"Private/Builder/ModResourceGraph.cpp",
			"Private/Builder/ModPlatformProfile.cpp",
			"Public/Format/ModPortableContent.h",
			"Private/Format/ModPortableCodec.cpp",
			"Private/Format/ModContentValidation.h",
			"Private/Format/ModSourceBindings.h",
			"Public/Cache/ModDerivedData.h"
		);
		inputs.Define(
			"UMF_TEXTURE_ENCODER",
			"Private/Builder/Texture",
			"Public/Format/Texture",
			"Private/Format/Texture/ModRenderTargetFormat.cpp",
			"Private/Format/Texture/ModTextureFields.h",
			"Public/Format/Niagara/ModVectorFieldFormat.h",
			Bulk + ".cpp",
			Bulk + ".h"
		);
		inputs.Define(
			"UMF_MATERIAL_ENCODER",
			"Private/Builder/Material",
			"Public/Format/Material",
			"Private/Format/Material",
			"Public/Format/Texture/ModVirtualBlockLayout.h",
			Shaders
		);
		inputs.Define(
			"UMF_NIAGARA_ENCODER",
			"Private/Builder/Niagara",
			"Public/Format/Niagara",
			"Private/Format/Niagara",
			"Private/Builder/Material/ModMaterialShaderMap.cpp",
			"Private/Builder/Material/ModMaterialShaderMap.h",
			"Private/Builder/Material/ModMaterialExport.h",
			"Private/Builder/Material/ModPreshaderImage.h",
			"Public/Format/Material",
			Shaders
		);
		inputs.Define(
			"UMF_VECTOR_FIELD_ENCODER",
			"Public/Format/Niagara/ModVectorFieldFormat.h",
			"Private/Format/Niagara/ModVectorFieldFormat.cpp"
		);
		inputs.Define(
			"UMF_STATIC_MESH_ENCODER",
			"Private/Builder/StaticMesh",
			"Public/Format/ModStaticMeshFormat.h",
			"Public/Format/ModNaniteFormat.h",
			Bulk + ".cpp",
			Bulk + ".h"
		);
		inputs.Define(
			"UMF_SKELETAL_MESH_ENCODER",
			"Private/Builder/SkeletalMesh",
			"Public/Format/SkeletalMesh",
			"Private/Builder/StaticMesh/ModStaticMeshResources.h",
			Bulk + ".cpp",
			Bulk + ".h"
		);
		inputs.Define("UMF_AUDIO_ENCODER", "Private/Builder/Audio", "Public/Format/Audio", Bulk + ".cpp", Bulk + ".h");
		inputs.Define("UMF_FONT_ENCODER", "Public/Format/Font", "Private/Format/Font");
		inputs.Define(
			"UMF_ANIMATION_ENCODER",
			"Private/Builder/Animation",
			"Public/Format/Animation",
			"Private/Format/Animation/ModAnimationStreams.cpp",
			"Public/Format/ModPerPlatformProperty.h"
		);
		inputs.Define("UMF_PHYSICS_ENCODER", "Private/Builder/Physics", "Public/Format/Physics");
		inputs.Define(
			"UMF_PER_PLATFORM_ENCODER",
			"Private/Builder/PerPlatform",
			"Public/Format/ModPerPlatformProperty.h"
		);
	}

	private void DefineWriters(ReadOnlyTargetRules Target)
	{
		var inputs = new ModContentBuildInputs(
			this,
			Target,
			"ModContent.Build.cs",
			"Public/Writer",
			"Private/Writer/ModContentWriter.cpp",
			"Public/Format/ModPortableContent.h",
			"Public/Format/ModPortableDependencies.h",
			"Public/Builder/ModResourceGraph.h",
			"Public/Format/Font/ModFontFaceFormat.h"
		);
		foreach (string backend in new[] { "Legacy", "Zen" })
		{
			string package = $"Private/Writer/Package/Mod{backend}Writer";
			inputs.Define(
				$"UMF_{backend.ToUpperInvariant()}_PACKAGE_WRITER",
				"Private/Writer/Package/ModPackageCache.cpp",
				"Public/Cache/ModDerivedData.h",
				"Private/Writer/Containers/ModIoStoreWriter.h",
				"Private/Writer/Package/ModPackageCache.h",
				"Private/Writer/Package/ModPackageLinker.cpp",
				"Private/Writer/Package/ModPackageLinker.h",
				package + ".cpp",
				package + ".h"
			);
		}
		inputs.Define(
			"UMF_PAK_WRITER",
			"Private/Writer/Registry",
			"Private/Writer/Containers/ModPakWriter.cpp",
			"Private/Writer/Containers/ModPakWriter.h"
		);
		// An IoStore installation writes a Pak alongside its .utoc and .ucas.
		inputs.Define("UMF_IOSTORE_WRITER", "Private/Writer/Registry", "Private/Writer/Containers");
	}
}

/// <summary>Records the source inputs of each native encoder when UBT evaluates the module.</summary>
internal sealed class ModContentBuildInputs
{
	readonly ModuleRules owner;
	readonly string configuration;
	readonly string[] shared;
	readonly Dictionary<string, byte[]> digests = new(StringComparer.Ordinal);

	public ModContentBuildInputs(ModuleRules owner, ReadOnlyTargetRules target, params string[] shared)
	{
		this.owner = owner;
		configuration = $"{target.Type}/{target.Configuration}";
		this.shared = shared;
	}

	// Keep the private definitions independent of checkout paths, host
	// newline conventions, timestamps and directory enumeration order.
	public void Define(string macro, params string[] sources)
	{
		var files = new SortedSet<string>(StringComparer.Ordinal);
		foreach (string entry in shared.Concat(sources))
		{
			string path = Path.GetFullPath(entry, owner.ModuleDirectory);
			if (Directory.Exists(path))
			{
				foreach (string file in Directory.EnumerateFiles(path, "*", SearchOption.AllDirectories))
				{
					if (Path.GetExtension(file) is ".h" or ".hpp" or ".inl" or ".cpp" or ".c")
					{
						files.Add(Relative(file));
					}
				}
			}
			else
			{
				files.Add(Relative(path));
			}
		}
		using var buffer = new MemoryStream();
		using var writer = new BinaryWriter(buffer, Encoding.UTF8, true);
		writer.Write(macro);
		writer.Write(configuration);
		foreach (string file in files)
		{
			if (!digests.TryGetValue(file, out var digest))
			{
				string path = Path.GetFullPath(file, owner.ModuleDirectory);
				string text = File.ReadAllText(path).ReplaceLineEndings("\n");
				digest = SHA256.HashData(Encoding.UTF8.GetBytes(text));
				digests.Add(file, digest);
				// Editing the implementation must also invalidate a cached
				// UBT makefile, even if no module rule was edited.
				owner.ExternalDependencies.Add(path);
			}
			writer.Write(file);
			writer.Write(digest);
		}
		writer.Flush();
		string id = Convert.ToHexString(SHA256.HashData(buffer.ToArray())).ToLowerInvariant();
		owner.PrivateDefinitions.Add($"{macro}=\"{id}\"");
	}

	string Relative(string path) => Path.GetRelativePath(owner.ModuleDirectory, path).Replace('\\', '/');
}
