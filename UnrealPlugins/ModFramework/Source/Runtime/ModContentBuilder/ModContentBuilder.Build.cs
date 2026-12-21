// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

/// <summary>Runtime dependencies for ModContentBuilder. All content production paths support cooked games.</summary>
public class ModContentBuilder : ModuleRules
{
	public ModContentBuilder(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "ModContentFormat" });
		PrivateDependencyModuleNames.AddRange(
			new[]
			{
				"Engine",
				"AssetRegistry",
				"Projects",
				"RHI",
				"RenderCore",
				"ImageCore",
				"PhysicsCore",
				"Chaos",
				"AudioPlatformConfiguration",
				"AudioExtensions",
				"libOpus",
				"ModContentCache",
			}
		);
		const string Format = "../ModContentFormat/";
		const string Bulk = "Private/ModExternalBulk";
		const string Shaders = "Private/ModShaderPrograms.cpp";
		var inputs = new ModContentBuildInputs(
			this,
			Target,
			"ModContentBuilder.Build.cs",
			"Public",
			"Private/ModResourceGraph.cpp",
			"Private/ModPlatformProfile.cpp",
			Format + "ModContentFormat.Build.cs",
			Format + "Public/ModPortableContent.h",
			Format + "Private/ModPortableCodec.cpp",
			Format + "Private/ModContentValidation.h",
			Format + "Private/ModSourceBindings.h",
			"../ModContentCache/Public/ModDerivedData.h"
		);
		inputs.Define(
			"UMF_TEXTURE_ENCODER",
			"Private/Texture",
			Format + "Public/Texture",
			Format + "Private/Texture/ModRenderTargetFormat.cpp",
			Format + "Private/Texture/ModTextureFields.h",
			Format + "Public/Niagara/ModVectorFieldFormat.h",
			Bulk + ".cpp",
			Bulk + ".h"
		);
		inputs.Define(
			"UMF_MATERIAL_ENCODER",
			"Private/Material",
			Format + "Public/Material",
			Format + "Private/Material",
			Format + "Public/Texture/ModVirtualBlockLayout.h",
			Shaders
		);
		inputs.Define(
			"UMF_NIAGARA_ENCODER",
			"Private/Niagara",
			Format + "Public/Niagara",
			Format + "Private/Niagara",
			"Private/Material/ModMaterialShaderMap.cpp",
			"Private/Material/ModMaterialShaderMap.h",
			"Private/Material/ModMaterialExport.h",
			"Private/Material/ModPreshaderImage.h",
			Format + "Public/Material",
			Shaders
		);
		inputs.Define(
			"UMF_VECTOR_FIELD_ENCODER",
			Format + "Public/Niagara/ModVectorFieldFormat.h",
			Format + "Private/Niagara/ModVectorFieldFormat.cpp"
		);
		inputs.Define(
			"UMF_STATIC_MESH_ENCODER",
			"Private/StaticMesh",
			Format + "Public/ModStaticMeshFormat.h",
			Format + "Public/ModNaniteFormat.h",
			Bulk + ".cpp",
			Bulk + ".h"
		);
		inputs.Define(
			"UMF_SKELETAL_MESH_ENCODER",
			"Private/SkeletalMesh",
			Format + "Public/SkeletalMesh",
			"Private/StaticMesh/ModStaticMeshResources.h",
			Bulk + ".cpp",
			Bulk + ".h"
		);
		inputs.Define("UMF_AUDIO_ENCODER", "Private/Audio", Format + "Public/Audio", Bulk + ".cpp", Bulk + ".h");
		inputs.Define("UMF_FONT_ENCODER", Format + "Public/Font", Format + "Private/Font");
		inputs.Define(
			"UMF_ANIMATION_ENCODER",
			"Private/Animation",
			Format + "Public/Animation",
			Format + "Private/Animation/ModAnimationStreams.cpp",
			Format + "Public/ModPerPlatformProperty.h"
		);
		inputs.Define("UMF_PHYSICS_ENCODER", "Private/Physics", Format + "Public/Physics");
		inputs.Define("UMF_PER_PLATFORM_ENCODER", "Private/PerPlatform", Format + "Public/ModPerPlatformProperty.h");
	}
}
