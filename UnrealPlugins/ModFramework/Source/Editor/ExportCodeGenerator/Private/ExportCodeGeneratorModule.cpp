// Copyright (c) 2026 Nelaric Contributors
/** @file ExportCodeGeneratorModule.cpp
 * @brief Registers exported Blueprints and host materials for cooking.
 */
#include "BlueprintDiscovery.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Blueprint.h"
#include "GameDelegates.h"
#include "HostContentExporter.h"
#include "Material/ModSurfaceProgram.h"
#include "Misc/PackageName.h"
#include "ModBlueprintExportReader.h"
#include "Modules/ModuleManager.h"

namespace Mod::ExportCodeGenerator
{
/// Supplies host packages while the Editor cook delegate is active.
class FExportCodeGeneratorModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		CookHandle = FGameDelegates::Get().GetModifyCookDelegate().AddRaw(
		    this, &FExportCodeGeneratorModule::AddHostPackagesToCook);
	}

	virtual void ShutdownModule() override
	{
		FGameDelegates::Get().GetModifyCookDelegate().Remove(CookHandle);
	}

private:
	void AddHostPackagesToCook(TConstArrayView<const ITargetPlatform*>, TArray<FName>& Packages, TArray<FName>&)
	{
		if (HostContent::IsEnabled())
		{
			// A host may use none of these shader owners in its own maps.
			// Cook them as normal assets for the selected target platforms.
			const TCHAR* const Surfaces[] = {
			    ModContent::SurfaceIR::TemplatePath,
			    ModContent::SurfaceIR::ColorTemplatePath,
			    ModContent::SurfaceIR::TextureTemplatePath,
			    ModContent::SurfaceIR::AdditiveTemplatePath,
			};
			for (const TCHAR* Path : Surfaces)
			{
				const FString Package = FPackageName::ObjectPathToPackageName(FString(Path));
				Packages.AddUnique(FName(*Package));
			}
		}
		IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
		for (const FAssetData& Asset : FindExportCandidates(Registry, GetExportContentRoots(), false))
		{
			BlueprintIntegration::FExportIdentity Identity;
			if (const auto* Blueprint = Cast<UBlueprint>(Asset.GetAsset());
			    Blueprint && BlueprintIntegration::ReadExportIdentity(*Blueprint, Identity))
			{
				Packages.AddUnique(Asset.PackageName);
			}
		}
	}

	FDelegateHandle CookHandle;
};
} // namespace Mod::ExportCodeGenerator

IMPLEMENT_MODULE(Mod::ExportCodeGenerator::FExportCodeGeneratorModule, ExportCodeGenerator);
