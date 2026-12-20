// Copyright (c) 2026 Nelaric Contributors
/** @file ModAnimationLoad.cpp
 * @brief Prevents the author editor from compressing isolated source
 * copies on an incompatible frame grid.
 */
#include "ModAnimationLoad.h"

#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Misc/PackagePath.h"
#include "Misc/ScopeExit.h"
#include "PackageMigrationContext.h"
#include "Packaging/ModProjectPackage.h"
#include "UObject/LinkerInstancingContext.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "UObject/PerPlatformProperties.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectThreadContext.h"
#include "UObject/UnrealType.h"

namespace Mod::Editor
{
struct FAnimationSourceLoad::FEntry
{
	explicit FEntry(UAnimSequence& Asset) : Sequence(&Asset)
	{
	}

	~FEntry()
	{
		Restore();
	}

	void Restore()
	{
		if (Rates)
		{
			// Some editor pose evaluations require the preview data. Finish
			// that work before replacing the temporary source clock.
			Sequence->WaitOnExistingCompression();
			*Rates = MoveTemp(Original);
			Rates = nullptr;
		}
	}

	TStrongObjectPtr<UAnimSequence> Sequence;
	FPerPlatformFrameRate Original;
	FPerPlatformFrameRate* Rates = nullptr;
};

FAnimationSourceLoad::FAnimationSourceLoad() = default;
FAnimationSourceLoad::~FAnimationSourceLoad() = default;

void FAnimationSourceLoad::RestoreRates()
{
	for (const auto& Entry : Entries)
	{
		Entry->Restore();
	}
}

bool FAnimationSourceLoad::Load(FName Source, const FString& Destination, const FLinkerInstancingContext* Instancing,
                                FString& Error)
{
	FPackagePath Path;
	if (!IsInGameThread() || !FPackagePath::TryFromPackageName(Source, Path))
	{
		Error = TEXT("Invalid animation source package: ") + Source.ToString();
		return false;
	}

	// A regular LoadPackage can schedule editor compression before
	// returning. Deserialize the model first and give PostLoad a valid
	// source clock, including when a clip references another sequence.
	auto* Context = FUObjectThreadContext::Get().GetSerializeContext();
	BeginLoad(Context);
	ON_SCOPE_EXIT
	{
		EndLoad(Context);
	};
	UPackage* Package = CreatePackage(*Destination);
	FLinkerLoad* Linker =
	    GetPackageLinker(Package, Path, LOAD_NoRedirects, nullptr, nullptr, &Context, nullptr, Instancing);
	if (!Linker)
	{
		Error = TEXT("Cannot load the animation source for ") + Destination;
		return false;
	}
	Linker->LoadAllObjects(true);
	return Protect(*Package, Error);
}

bool FAnimationSourceLoad::Protect(UPackage& Package, FString& Error)
{
	// Do not load any other assets inside the package iteration callback.
	TArray<UObject*> Objects;
	GetObjectsWithPackage(&Package, Objects, true, RF_Transient, EInternalObjectFlags::Garbage);
	for (UObject* Object : Objects)
	{
		if (Object->GetClass() != UAnimSequence::StaticClass() || Object->IsTemplate() ||
		    !Object->HasAnyFlags(RF_NeedPostLoad))
		{
			continue;
		}
		UAnimSequence& Asset = *CastChecked<UAnimSequence>(Object);
		FEntry& Entry = *Entries.Add_GetRef(MakeUnique<FEntry>(Asset));
		const auto* Field = FindFProperty<FStructProperty>(Asset.GetClass(), TEXT("PlatformTargetFrameRate"));
		const auto* Model = Asset.GetDataModelInterface().GetInterface();
		if (!Field || Field->Struct != FPerPlatformFrameRate::StaticStruct() || !Model)
		{
			Error = TEXT("Missing animation source model or target rates in ") + Package.GetName();
			return false;
		}
		const FFrameRate SourceRate = Model->GetFrameRate();
		if (SourceRate.Numerator <= 0 || SourceRate.Denominator <= 0)
		{
			Error = TEXT("Invalid source animation frame rate in ") + Package.GetName();
			return false;
		}
		// Generate the editor preview on the source clock so that the
		// last sample is valid independently of the host platform.
		Entry.Rates = Field->ContainerPtrToValuePtr<FPerPlatformFrameRate>(&Asset);
		Entry.Original = MoveTemp(*Entry.Rates);
		*Entry.Rates = FPerPlatformFrameRate(SourceRate);
	}
	return true;
}

void FAnimationSourceLoad::OnMigration(UE::AssetTools::FPackageMigrationContext& Context, const FProjectModStage& Stage,
                                       FString& Error)
{
	using EStep = UE::AssetTools::FPackageMigrationContext::EPackageMigrationStep;
	if (Context.GetCurrentStep() == EStep::InstancedPackagesLoaded)
	{
		RestoreRates();
	}
	else if (Context.GetCurrentStep() == EStep::InstancedPackagesSaved)
	{
		// Release before AssetTools cleans up the temporary packages.
		Entries.Reset();
	}
	else if (Context.GetCurrentStep() == EStep::InTheWayPackagesMoved && !Stage.AnimationSources.IsEmpty())
	{
		// The destination names are now free. Use AssetTools' own mapping
		// for every imported package, including skeletons and additive bases.
		const FString Root = Context.GetDestinationMountPoint().GetRootPath();
		FLinkerInstancingContext Instancing;
		for (const auto& Item : Context.GetMigrationPackagesData())
		{
			if (Item.bNeedInstancedLoad && Item.GetInstancedPackageName().StartsWith(Root, ESearchCase::CaseSensitive))
			{
				Instancing.AddPackageMapping(FName(*Item.GetOriginalPackageName()),
				                             FName(*Item.GetInstancedPackageName()));
			}
		}
		for (FName Source : Stage.AnimationSources)
		{
			const FName Target = Instancing.RemapPackage(Source);
			if (Target != Source && !Load(Source, Target.ToString(), &Instancing, Error))
			{
				return;
			}
		}
	}
}

bool FAnimationSourceLoad::Open(const FProjectModStage& Stage, FString& Error)
{
	const FString Root = TEXT("/") + Stage.PluginName + TEXT("/");
	for (FName Source : Stage.AnimationSources)
	{
		const FString* Name = Stage.MigratedPackages.Find(Source);
		if (!Name || !Name->StartsWith(Root, ESearchCase::CaseSensitive))
		{
			Error = TEXT("Missing migrated animation package for ") + Source.ToString();
			return false;
		}
		if (!Load(FName(**Name), *Name, nullptr, Error))
		{
			return false;
		}
		// Finish package-level post-load processing with the same preview
		// clock. The initial linker pass alone only serializes the exports.
		if (!LoadPackage(nullptr, **Name, LOAD_NoRedirects))
		{
			Error = TEXT("Cannot finish loading the migrated animation: ") + *Name;
			return false;
		}
	}
	RestoreRates();
	return true;
}
} // namespace Mod::Editor
