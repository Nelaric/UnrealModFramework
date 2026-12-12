// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentCompiler.cpp
 * @brief Binds the author SDK's host catalog to one migrated source snapshot and its portable packages.
 */
#include "ModContentCompiler.h"

#include "ModPortableArchive.h"
#include "World/ModWorldCompiler.h"
#include "ModPortableProgram.h"
#include "SourceCollector/ModSourceCollector.h"
#include "Packaging/ModProjectPackage.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/EngineVersion.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/MemoryReader.h"
#include "UObject/ObjectVersion.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace Mod::Editor
{
namespace ContentCompilation
{
using namespace ModContent;

constexpr int64 MaxHostBytes = 256ll * 1024 * 1024;

bool ReadContract(const FString& SDK, const FJsonObject& Settings, TSharedPtr<FJsonObject>& Out, FString& Error)
{
	const FString Path = SDK / TEXT("Resources/HostContentContract.json");
	TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Path));
	FString Expected, Identity;
	if (!Settings.TryGetStringField(TEXT("hostContentSha256"), Expected) ||
	    !Settings.TryGetStringField(TEXT("hostContentDigest"), Identity) || Identity.Len() != 64 || !File ||
	    File->TotalSize() <= 0 || File->TotalSize() > MaxHostBytes)
	{
		Error = TEXT("The author SDK is missing its host content contract.");
		return false;
	}
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(File->TotalSize()));
	File->Serialize(Bytes.GetData(), Bytes.Num());
	if (File->IsError() || !Expected.Equals(Digest(Bytes), ESearchCase::CaseSensitive))
	{
		Error = TEXT("The author SDK host content contract failed its integrity check.");
		return false;
	}
	// The generator verifies and writes a canonical JSON object. Authenticate those exact bytes before parsing.
	FMemoryReader Reader(Bytes);
	FString Format, DigestValue;
	int32 Version = 0;
	const TSharedPtr<FJsonObject>* Engine = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<UTF8CHAR>::Create(&Reader), Out) || !Out ||
	    !Out->TryGetStringField(TEXT("format"), Format) || Format != TEXT("UMF.HostContentContract") ||
	    !Out->TryGetNumberField(TEXT("schemaVersion"), Version) || Version != 1 ||
	    !Out->TryGetStringField(TEXT("hostContentDigest"), DigestValue) ||
	    !Identity.Equals(DigestValue, ESearchCase::CaseSensitive) ||
	    !Out->TryGetObjectField(TEXT("engineContract"), Engine) || !*Engine ||
	    !Out->HasTypedField<EJson::Object>(TEXT("registeredCustomVersions")) ||
	    !Out->HasTypedField<EJson::Object>(TEXT("hostAssetCatalog")) ||
	    !Out->HasTypedField<EJson::Object>(TEXT("scriptObjectCatalog")))
	{
		Error = TEXT("Invalid portable content protocol in the author SDK.");
		return false;
	}
	uint32 Changelist = 0, Revision = 0;
	int32 UE4 = 0, UE5 = 0, Licensee = 0;
	if (!(*Engine)->TryGetNumberField(TEXT("portableContentVersion"), Revision) || Revision != ContentVersion ||
	    !(*Engine)->TryGetNumberField(TEXT("changelist"), Changelist) ||
	    Changelist != FEngineVersion::Current().GetChangelist() ||
	    !(*Engine)->TryGetNumberField(TEXT("packageFileUE4"), UE4) || UE4 != GPackageFileUEVersion.FileVersionUE4 ||
	    !(*Engine)->TryGetNumberField(TEXT("packageFileUE5"), UE5) || UE5 != GPackageFileUEVersion.FileVersionUE5 ||
	    !(*Engine)->TryGetNumberField(TEXT("licenseeVersion"), Licensee) || Licensee != GPackageFileLicenseeUEVersion)
	{
		Error = TEXT("The SDK and this installed editor use different package serialization versions.");
		return false;
	}
	return true;
}

/// Index lookups are case-sensitive so a path valid on Windows will still resolve on Linux.
struct FHostImports
{
	const FJsonObject& Scripts;
	const FJsonObject& Versions;
	TSet<FString> Packages;
	TSet<FString> Assets;
	TMap<FString, FString> AssetClasses;
	FString Root;

	FHostImports(const FJsonObject& Contract, const FString& PluginName)
	    : Scripts(*Contract.GetObjectField(TEXT("scriptObjectCatalog"))),
	      Versions(*Contract.GetObjectField(TEXT("registeredCustomVersions"))), Root(TEXT("/") + PluginName + TEXT("/"))
	{
		const auto& Catalog = Contract.GetObjectField(TEXT("hostAssetCatalog"));
		for (const auto& Pair : Catalog->Values)
		{
			const TSharedPtr<FJsonObject>* Item = nullptr;
			FString Package, GeneratedClass;
			if (Pair.Value && Pair.Value->TryGetObject(Item) && *Item &&
			    (*Item)->TryGetStringField(TEXT("package"), Package))
			{
				Packages.Add(Package);
				Assets.Add(Pair.Key);
				FString ClassPath;
				if ((*Item)->TryGetStringField(TEXT("class"), ClassPath))
				{
					AssetClasses.Add(Pair.Key, MoveTemp(ClassPath));
				}
				if ((*Item)->TryGetStringField(TEXT("generatedClass"), GeneratedClass))
				{
					Assets.Add(GeneratedClass);
				}
			}
		}
	}

	bool HasScript(const FString& Path) const
	{
		if (Scripts.HasField(Path))
		{
			return true;
		}
#if defined(UMF_WITH_GAME_EXPORT) && UMF_WITH_GAME_EXPORT
		// GameExport is generated from this SDK's API contract after the host catalogs have been captured.
		// Only symbols actually linked into the generated module can fill this namespace.
		if (Path == TEXT("/Script/GameExport") ||
		    Path.StartsWith(TEXT("/Script/GameExport."), ESearchCase::CaseSensitive))
		{
			const UObject* Projection = FindObject<UObject>(nullptr, *Path);
			return Projection && Projection->HasAnyFlags(RF_Public) && !Projection->IsEditorOnly() &&
			       Projection->GetPathName().Equals(Path, ESearchCase::CaseSensitive);
		}
#endif
		return false;
	}

	bool HasImport(const FPortableImport& Import, const FString& Path) const
	{
		if (Path.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive))
		{
			return HasScript(Path);
		}
		if (!Import.Outer)
		{
			return Packages.Contains(Path);
		}
		// Only the top-level host asset has an independent registry record.
		int32 Separator;
		if (Path.FindChar(TEXT(':'), Separator))
		{
			return Assets.Contains(Path.Left(Separator));
		}
		if (const FString* Class = AssetClasses.Find(Path))
		{
			return Class->Equals(Import.ClassPackage + TEXT(".") + Import.ClassName, ESearchCase::CaseSensitive);
		}
		return Assets.Contains(Path);
	}

	bool CheckPackage(const FPortablePackage& Package, FString& Error) const
	{
		for (const auto& Version : Package.CustomVersions)
		{
			int32 HostVersion = 0;
			if (!Versions.TryGetNumberField(Version.Key.ToString(EGuidFormats::DigitsLower), HostVersion) ||
			    HostVersion != Version.Version)
			{
				Error = TEXT("Unknown host serialization version ") + Version.Key.ToString();
				return false;
			}
		}
		for (const FString& Soft : Package.SoftReferences)
		{
			if (!Soft.StartsWith(Root, ESearchCase::CaseSensitive) && !Packages.Contains(Soft) && !HasScript(Soft))
			{
				Error = TEXT("Unresolved host soft package ") + Soft;
				return false;
			}
		}
		// The compiler emits outer imports first. Bound traversal even if an adapter supplied an invalid graph.
		TArray<FString> Paths;
		for (const auto& Import : Package.Imports)
		{
			if (Import.Outer > 0 || Import.Outer < -Paths.Num())
			{
				Error = TEXT("Invalid imported outer for ") + Import.ObjectName;
				return false;
			}
			FString Path = Import.ObjectName;
			if (Import.Outer)
			{
				const int32 Parent = -Import.Outer - 1;
				const FString& Outer = Paths[Parent];
				Path = Outer + (Outer.Contains(TEXT(".")) && !Outer.Contains(TEXT(":")) ? TEXT(":") : TEXT(".")) + Path;
			}
			if (Path.Len() > 4096)
			{
				Error = TEXT("Imported object path is too long.");
				return false;
			}
			if (!Path.StartsWith(Root, ESearchCase::CaseSensitive) && !HasImport(Import, Path))
			{
				Error = TEXT("Missing or incompatible host import ") + Path + TEXT(" (") + Import.ClassPackage +
				        TEXT(".") + Import.ClassName + TEXT(")");
				return false;
			}
			Paths.Add(MoveTemp(Path));
		}
		return true;
	}
};

bool CompilePackages(const FProjectModStage& Stage, TConstArrayView<FSourceFile> Files, const FHostImports& Host,
                     double Deadline, FPortableContent& Content, FString& Error)
{
	const FString Directory = FPaths::ConvertRelativePathToFull(Stage.ContentDirectory) + TEXT("/");
	if (FPackageName::MountPointExists(Host.Root))
	{
		Error = TEXT("The author package namespace is already mounted: ") + Host.Root;
		return false;
	}
	// Migration releases the temporary mount. Re-open the saved copy so references are resolved under its final GUID.
	FPackageName::RegisterMountPoint(Host.Root, Directory);
	ON_SCOPE_EXIT
	{
		FPackageName::UnRegisterMountPoint(Host.Root, Directory);
	};
	FWorldSources Worlds;
	if (!Worlds.Build(Files, Error))
	{
		return false;
	}
	for (const auto& File : Files)
	{
		if (!FPackageName::IsPackageExtension(*FPaths::GetExtension(File.Path)) || Worlds.IsExternal(File.Path))
		{
			continue;
		}
		if (FPlatformTime::Seconds() >= Deadline)
		{
			Error = TEXT("The portable compiler exceeded its time budget.");
			return false;
		}
		const FString Name = Host.Root + FPaths::ChangeExtension(File.Path, TEXT(""));
		UPackage* Package = LoadPackage(nullptr, *Name, LOAD_NoRedirects);
		if (!Package || !Package->GetName().Equals(Name, ESearchCase::CaseSensitive))
		{
			Error = TEXT("Cannot open migrated package ") + Name;
			return false;
		}
		Package->FullyLoad();
		const int32 First = Content.Packages.Num();
		const bool bMap = File.Path.EndsWith(TEXT(".umap"), ESearchCase::CaseSensitive);
		if (bMap ? !Worlds.Compile(*Package, Content, Deadline, Error)
		         : !CompilePackage(*Package, Content.Packages.AddDefaulted_GetRef(), Error))
		{
			Error = Name + TEXT(": ") + Error;
			return false;
		}
		// Every generated cell has its own imports and versions.
		for (int32 Index = First; Index < Content.Packages.Num(); ++Index)
		{
			const FPortablePackage& Graph = Content.Packages[Index];
			if (!Host.CheckPackage(Graph, Error))
			{
				Error = Graph.PackageName + TEXT(": ") + Error;
				return false;
			}
		}
	}
	Content.Packages.Sort([](const FPortablePackage& A, const FPortablePackage& B)
	                      { return A.PackageName.Compare(B.PackageName, ESearchCase::CaseSensitive) < 0; });
	return true;
}
} // namespace ContentCompilation

bool CompilePortableContent(const FProjectModStage& Stage, const FString& SDK, const FJsonObject& Settings,
                            double Deadline, ModContent::FPortablePayload& Out, FString& Error)
{
	using namespace ContentCompilation;
	TSharedPtr<FJsonObject> Contract;
	if (!IsInGameThread() || !FMath::IsFinite(Deadline) || FPlatformTime::Seconds() >= Deadline)
	{
		Error = TEXT("Portable compilation requires a live author editor commandlet and a valid time budget.");
		return false;
	}
	if (!ReadContract(SDK, Settings, Contract, Error))
	{
		return false;
	}
	FPortableContent Graph;
	Graph.PluginName = Stage.PluginName;
	Graph.ContractDigest = Contract->GetStringField(TEXT("hostContentDigest"));
	Graph.Changelist = FEngineVersion::Current().GetChangelist();
	FHostImports Host(*Contract, Stage.PluginName);
	TArray<FSourceFile> Files;
	if (!CollectSourceContent(Stage, Deadline, Files, Error) ||
	    !CompilePackages(Stage, Files, Host, Deadline, Graph, Error))
	{
		return false;
	}
	FPortablePayload Encoded;
	if (!EncodeContent(Files, Graph, Encoded, Error) || !ValidateProgramBindings(Graph, *Contract, Error))
	{
		return false;
	}
	Out = MoveTemp(Encoded);
	return true;
}
} // namespace Mod::Editor
