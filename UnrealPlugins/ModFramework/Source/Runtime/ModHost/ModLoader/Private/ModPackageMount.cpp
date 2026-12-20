// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageMount.cpp
 * @brief Checks host imports and stages native mounts for batch publication.
 */
#include "ModPackageMount.h"
#include "ModPackageFormat.h"
#include "ModHostObjectImports.h"

#include "Algo/AllOf.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/AssetRegistryState.h"
#include "Blueprint/BlueprintSupport.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProperties.h"
#include "IO/IoContainerHeader.h"
#include "IO/IoDispatcher.h"
#include "IO/PackageStore.h"
#include "IPlatformFilePak.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "Serialization/MemoryReader.h"
#include "ShaderCodeLibrary.h"
#include "UObject/Class.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#if WITH_EDITOR
#include "Engine/World.h"
#include "UObject/GarbageCollection.h"
#include "UObject/UObjectHash.h"
#endif

#if WITH_EDITOR && PLATFORM_WINDOWS
#include "Misc/CommandLine.h"
#include "Misc/PackagePath.h"
#include "Misc/Parse.h"
#include "Serialization/AsyncPackageLoader.h"
#include "UObject/PackageResourceManager.h"
#endif

namespace Mod::Loader::Private
{
namespace
{
constexpr int32 MaxNativeFiles = 262144;
constexpr int64 MaxRegistrySize = 64 * 1024 * 1024;
constexpr uint64 MaxContainerHeaderSize = 32 * 1024 * 1024;

} // namespace

/// Physical and virtual paths for one native container.
struct FContainerMount
{
	FString PakPath;
	FString VirtualMountPoint;
	FIoChunkId HeaderChunk = FIoChunkId::InvalidChunkId;
};

/// Preflight data retained only until the batch commits.
struct FMountPlan
{
	TArray<FContainerMount> Containers;
	TSet<FString> FilePaths;
	TSet<FName> Packages;
	TSet<FIoChunkId> IoChunks;
	FString RegistryPath;
	TSharedPtr<FAssetRegistryState> Registry;
	bool bHasShaderLibrary = false;
};

namespace
{
FPakPlatformFile* GetPakPlatform()
{
	return static_cast<FPakPlatformFile*>(FPlatformFileManager::Get().FindPlatformFile(TEXT("PakFile")));
}

#if PLATFORM_ANDROID || PLATFORM_IOS
bool ResolveMobileContainer(const FNativeContainer& Staged, FNativeContainer& Container, FLoadResult& Result)
{
	// Only the backing files use sandbox paths. Keep the registry, shaders and mount points in UE's namespace.
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	Container.PakPath = Files.ConvertToAbsolutePathForExternalAppForRead(*Staged.PakPath);
	if (!Files.FileExists(*Container.PakPath))
	{
		return Fail(Result, ELoadError::CacheFailure, TEXT("The staged Pak is unavailable in the application cache."));
	}
	if (!Staged.TocPath.IsEmpty())
	{
		// FPakPlatformFile derives both sidecars from the Pak path when mounting the container.
		Container.TocPath = Files.ConvertToAbsolutePathForExternalAppForRead(*Staged.TocPath);
		const FString DataPath =
		    Files.ConvertToAbsolutePathForExternalAppForRead(*FPaths::ChangeExtension(Staged.TocPath, TEXT("ucas")));
		const FString ExpectedToc = FPaths::ChangeExtension(Container.PakPath, TEXT("utoc"));
		const FString ExpectedData = FPaths::ChangeExtension(Container.PakPath, TEXT("ucas"));
		if (!Container.TocPath.Equals(ExpectedToc, ESearchCase::CaseSensitive) ||
		    !DataPath.Equals(ExpectedData, ESearchCase::CaseSensitive) || !Files.FileExists(*Container.TocPath) ||
		    !Files.FileExists(*DataPath))
		{
			return Fail(Result, ELoadError::CacheFailure, TEXT("The staged IoStore files must be beside their Pak."));
		}
	}
	return true;
}
#endif

bool UnmountContainer(FPakPlatformFile& Platform, const FString& PakPath, FIoChunkId HeaderChunk)
{
	return Platform.Unmount(*PakPath) && (!HeaderChunk.IsValid() || !FIoDispatcher::Get().DoesChunkExist(HeaderChunk));
}

bool ReadNativeMountPoint(FString Path, FString& OutRelative)
{
	FPaths::NormalizeFilename(Path);
	// UAT stages mounted filenames relative to the build root.
	Path.RemoveFromStart(TEXT("../../../"), ESearchCase::CaseSensitive);
	Path.RemoveFromEnd(TEXT("/"), ESearchCase::CaseSensitive);
	if (!Path.IsEmpty() && !IsSafeRelativePath(Path))
	{
		return false;
	}
	OutRelative = MoveTemp(Path);
	return true;
}

bool RecordNativeFile(const FPreparedPackage& Package, const FString& Path, FMountPlan& Plan, FName& OutPackage)
{
	const bool bInContent = Path.StartsWith(Package.ContentRelativePath, ESearchCase::IgnoreCase);
	const FString PluginRegistry = Package.ContentRelativePath.LeftChop(8) + TEXT("AssetRegistry.bin");
	if (!IsSafeRelativePath(Path) || (!bInContent && !Path.Equals(PluginRegistry, ESearchCase::IgnoreCase)) ||
	    Plan.FilePaths.Num() >= MaxNativeFiles || Plan.FilePaths.Contains(Path.ToLower()))
	{
		return false;
	}
	const FString Extension = FPaths::GetExtension(Path).ToLower();
	if (PackageWire::IsExecutableOrContainer(Path))
	{
		return false;
	}
	Plan.FilePaths.Add(Path.ToLower());
	if (FPaths::GetCleanFilename(Path).Equals(TEXT("AssetRegistry.bin"), ESearchCase::IgnoreCase))
	{
		if (!Plan.RegistryPath.IsEmpty() || !Path.Equals(PluginRegistry, ESearchCase::CaseSensitive))
		{
			return false;
		}
		Plan.RegistryPath = FPaths::Combine(Package.StageRoot, Path);
	}
	if (Extension == TEXT("ushaderbytecode") || Extension == TEXT("ushadercode") || Extension == TEXT("metalmap"))
	{
		Plan.bHasShaderLibrary = true;
	}
	if (Extension == TEXT("uasset") || Extension == TEXT("umap"))
	{
		const FString LongName = TEXT("/") + Package.PluginName + TEXT("/") +
		                         FPaths::ChangeExtension(Path.Mid(Package.ContentRelativePath.Len()), TEXT(""));
		if (!FPackageName::IsValidTextForLongPackageName(LongName))
		{
			return false;
		}
		OutPackage = FName(*LongName);
		if (Plan.Packages.Contains(OutPackage))
		{
			return false;
		}
		Plan.Packages.Add(OutPackage);
	}
	return true;
}

// Portable artifacts always store the registry uncompressed. Inspect
// its entry before exposing any mount point or virtual filename.
bool ReadPortableRegistry(FPakFile& Pak, IPlatformFile* Platform, const FPakEntry& Entry, FMountPlan& Plan)
{
	const auto& Info = Pak.GetInfo();
	const int64 HeaderSize = Entry.GetSerializedSize(Info.Version);
	if (Entry.CompressionMethodIndex != 0 || Entry.Size <= 0 || Entry.Size > MaxRegistrySize ||
	    Entry.Size != Entry.UncompressedSize || Entry.Offset < 0 || Info.IndexOffset < HeaderSize ||
	    Entry.Offset > Info.IndexOffset - HeaderSize - Entry.Size)
	{
		return false;
	}
	auto Reader = Pak.GetSharedReader(Platform);
	if (!Reader || Reader->TotalSize() < Info.IndexOffset)
	{
		return false;
	}
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(Entry.Size));
	Reader->Seek(Entry.Offset + HeaderSize);
	Reader->Serialize(Bytes.GetData(), Entry.Size);
	if (Reader->IsError() || Reader->Tell() != Entry.Offset + HeaderSize + Entry.Size)
	{
		return false;
	}

	FMemoryReaderView File(MakeMemoryView(Bytes), true);
	FAssetRegistryLoadOptions Options;
	Options.bLoadDependencies = false;
	Options.bLoadPackageData = false;
	Plan.Registry = MakeShared<FAssetRegistryState>();
	return Plan.Registry->Load(File, Options) && !File.IsError() && Plan.Registry->GetNumAssets() <= MaxNativeFiles;
}

bool InspectPak(const FPreparedPackage& Package, const FNativeContainer& Container, IPlatformFile* Platform,
                FMountPlan& Plan, FContainerMount& OutMount, FLoadResult& Result)
{
	const bool bSigned = FCoreDelegates::GetPakSigningKeysDelegate().IsBound();
	const FString Signature = FPaths::ChangeExtension(Container.PakPath, TEXT("sig"));
	if (bSigned && !IPlatformFile::GetPlatformPhysical().FileExists(*Signature))
	{
		return Fail(Result, ELoadError::InvalidContainer, TEXT("The host requires a native Pak signature."));
	}
	TRefCountPtr<FPakFile> Pak = MakeRefCount<FPakFile>(Platform, *Container.PakPath, bSigned, true);
	FString RelativeMount;
	if (!Pak->IsValid() || (bSigned && !Pak->PassedSignatureChecks()) || Pak->GetInfo().bEncryptedIndex ||
	    Pak->GetInfo().EncryptionKeyGuid.IsValid() || Pak->GetNumFiles() > MaxNativeFiles ||
	    Container.PakPath.EndsWith(TEXT("_P.pak"), ESearchCase::IgnoreCase) ||
	    !ReadNativeMountPoint(Pak->GetMountPoint(), RelativeMount))
	{
		return Fail(Result, ELoadError::InvalidContainer, TEXT("A Pak is invalid, encrypted, or uses a patch mount."));
	}
	for (FPakFile::FPakEntryIterator It(*Pak, true); It; ++It)
	{
		const FString* Name = It.TryGetFilename();
		FName PackageName;
		if (!Name || !IsSafeRelativePath(*Name) || It.Info().IsDeleteRecord() || It.Info().IsEncrypted() ||
		    !RecordNativeFile(Package, FPaths::Combine(RelativeMount, *Name), Plan, PackageName) ||
		    (Package.Backend == EBackend::IoStore && !PackageName.IsNone()))
		{
			return Fail(Result, ELoadError::InvalidContainer,
			            TEXT("A Pak entry is ambiguous, encrypted, deleted, or outside the mod's cooked layout."));
		}
		if (Package.bPortable && FPaths::GetCleanFilename(*Name) == TEXT("AssetRegistry.bin") &&
		    !ReadPortableRegistry(*Pak, Platform, It.Info(), Plan))
		{
			return Fail(Result, ELoadError::InvalidContainer, TEXT("Invalid portable asset registry."));
		}
	}
	OutMount.PakPath = Container.PakPath;
	OutMount.VirtualMountPoint = FPaths::CreateStandardFilename(FPaths::Combine(Package.StageRoot, RelativeMount));
	return true;
}

bool InspectIoStore(const FPreparedPackage& Package, const FNativeContainer& Container, FMountPlan& Plan,
                    FContainerMount& OutMount, FLoadResult& Result)
{
	FIoStoreReader Reader;
	const FIoStatus OpenStatus = Reader.Initialize(FPaths::ChangeExtension(Container.TocPath, TEXT("")), {});
	FString RelativeMount;
	if (!OpenStatus.IsOk() || !Reader.GetContainerId().IsValid() || Reader.GetChunkCount() > MaxNativeFiles ||
	    !EnumHasAnyFlags(Reader.GetContainerFlags(), EIoContainerFlags::Indexed) ||
	    EnumHasAnyFlags(Reader.GetContainerFlags(), EIoContainerFlags::Encrypted | EIoContainerFlags::OnDemand) ||
	    !ReadNativeMountPoint(Reader.GetDirectoryIndexReader().GetMountPoint(), RelativeMount))
	{
		return Fail(Result, ELoadError::InvalidContainer,
		            TEXT("The IoStore table must be readable, indexed, and unencrypted."));
	}
	OutMount.HeaderChunk = CreateIoChunkId(Reader.GetContainerId().Value(), 0, EIoChunkType::ContainerHeader);
	TIoStatusOr<FIoStoreTocChunkInfo> HeaderInfo = Reader.GetChunkInfo(OutMount.HeaderChunk);
	if (!HeaderInfo.IsOk() || HeaderInfo.ValueOrDie().Size > MaxContainerHeaderSize)
	{
		return Fail(Result, ELoadError::InvalidContainer,
		            TEXT("The IoStore container header is missing or oversized."));
	}
	TIoStatusOr<FIoBuffer> HeaderData = Reader.Read(OutMount.HeaderChunk, FIoReadOptions());
	if (!HeaderData.IsOk())
	{
		return Fail(Result, ELoadError::InvalidContainer, TEXT("The IoStore container header could not be read."));
	}
	const FIoBuffer& Bytes = HeaderData.ValueOrDie();
	FMemoryReaderView HeaderReader(FMemoryView(Bytes.Data(), Bytes.DataSize()));
	FIoContainerHeader Header;
	HeaderReader << Header;
	if (HeaderReader.IsError() || Header.ContainerId != Reader.GetContainerId() ||
	    !Header.OptionalSegmentPackageIds.IsEmpty() || !Header.PackageRedirects.IsEmpty() ||
	    !Header.LocalizedPackages.IsEmpty() || Header.PackageIds.Num() > MaxNativeFiles)
	{
		return Fail(Result, ELoadError::InvalidContainer,
		            TEXT("The IoStore header has invalid package IDs, redirects, or optional packages."));
	}
	TSet<FPackageId> ListedIds;
	for (FPackageId Id : Header.PackageIds)
	{
		ListedIds.Add(Id);
	}
	TSet<FPackageId> Exports;
	Reader.EnumerateChunks(
	    [&](FIoStoreTocChunkInfo&& Chunk)
	    {
		    if (Chunk.ChunkType == EIoChunkType::ShaderCode)
		    {
			    // Shader code chunks can be shared by content hash.
			    return true;
		    }
		    if (Plan.IoChunks.Num() >= MaxNativeFiles || Plan.IoChunks.Contains(Chunk.Id) ||
		        FIoDispatcher::Get().DoesChunkExist(Chunk.Id))
		    {
			    return Fail(Result, ELoadError::Conflict, TEXT("An IoStore chunk is already present."));
		    }
		    Plan.IoChunks.Add(Chunk.Id);
		    if (Chunk.ChunkType == EIoChunkType::ScriptObjects)
		    {
			    return Fail(Result, ELoadError::InvalidContainer, TEXT("Mods cannot replace the script object table."));
		    }
		    if (Chunk.ChunkType == EIoChunkType::ShaderCodeLibrary)
		    {
			    Plan.bHasShaderLibrary = true;
		    }
		    if (Chunk.ChunkType == EIoChunkType::ExportBundleData)
		    {
			    FName PackageName;
			    // The directory index returns the full staged filename, including its mount point.
			    Chunk.FileName.RemoveFromStart(TEXT("../../../"), ESearchCase::CaseSensitive);
			    if (!Chunk.bHasValidFileName || !RecordNativeFile(Package, Chunk.FileName, Plan, PackageName) ||
			        PackageName.IsNone())
			    {
				    return Fail(Result, ELoadError::InvalidContainer,
				                TEXT("An IoStore package is outside the mod root."));
			    }
			    const FPackageId Id = FPackageId::FromName(PackageName);
			    if (!ListedIds.Contains(Id) ||
			        Chunk.Id != CreateIoChunkId(Id.Value(), 0, EIoChunkType::ExportBundleData))
			    {
				    return Fail(Result, ELoadError::InvalidContainer,
				                TEXT("An IoStore export does not match its cooked package identity."));
			    }
			    Exports.Add(Id);
		    }
		    return true;
	    });
	if (!Result.IsSuccess())
	{
		return false;
	}
	if (ListedIds.Num() != Header.PackageIds.Num() || Exports.Num() != ListedIds.Num())
	{
		return Fail(Result, ELoadError::InvalidContainer,
		            TEXT("The IoStore package table disagrees with its directory."));
	}
	FPackageStore& Store = FPackageStore::Get();
	FPackageStoreReadScope ReadScope(Store);
	for (FPackageId Id : ListedIds)
	{
		FPackageStoreEntry Entry;
		const EPackageStoreEntryStatus Status = Store.GetPackageStoreEntry(Id, NAME_None, Entry);
		if (Status != EPackageStoreEntryStatus::Missing && Status != EPackageStoreEntryStatus::None)
		{
			return Fail(Result, ELoadError::Conflict, TEXT("An IoStore package identity already exists in the host."));
		}
	}
	return true;
}

// A CDO can itself be an instance of UClass or UFunction. Only a native
// declaration carries the flags and native entry point of that declaration.
bool IsNativeDeclaration(const UClass* Class)
{
	return IsValid(Class) && Class->HasAnyFlags(RF_Public) &&
	       !Class->HasAnyFlags(RF_ClassDefaultObject | RF_NewerVersionExists | RF_NeedLoad | RF_NeedPostLoad |
	                           RF_BeginDestroyed | RF_FinishDestroyed) &&
	       Class->HasAnyClassFlags(CLASS_Native) && !Class->HasAnyClassFlags(CLASS_NewerVersionExists) &&
	       Class->GetOuter() == Class->GetPackage() && Class->GetPackage()->HasAnyPackageFlags(PKG_CompiledIn);
}

bool IsNativeDefault(const UObject& Object, const UPackage* Script)
{
	const UClass* Type = Object.GetClass();
	return Object.HasAllFlags(RF_Public | RF_ClassDefaultObject | RF_ArchetypeObject) &&
	       !Object.HasAnyFlags(RF_DefaultSubObject) && IsNativeDeclaration(Type) && Type->GetOuter() == Script &&
	       Object.GetOuter() == Script && Type->GetDefaultObject(false) == &Object &&
	       Type->GetDefaultObjectName() == Object.GetFName();
}

// Resolve compiled-in objects only. Loading a module or asset on demand here
// would allow an unmounted archive to trigger host initialization.
UObject* ResolveScriptObject(const FString& Path)
{
	if (!Path.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive) || Path.Len() > 4096)
	{
		return nullptr;
	}
	int32 Separator;
	const bool bHasObject = Path.FindChar(TEXT('.'), Separator);
	const FString PackageName = bHasObject ? Path.Left(Separator) : Path;
	if (PackageName.Len() >= NAME_SIZE || !FPackageName::IsValidTextForLongPackageName(PackageName))
	{
		return nullptr;
	}
	auto* Script = FindPackage(nullptr, *PackageName);
	if (!IsValid(Script) || !Script->HasAnyPackageFlags(PKG_CompiledIn) ||
	    Script->HasAnyPackageFlags(PKG_EditorOnly | PKG_UncookedOnly | PKG_Developer) ||
	    !Script->GetName().Equals(PackageName, ESearchCase::IgnoreCase))
	{
		return nullptr;
	}
	if (!bHasObject)
	{
		return Script;
	}

	UObject* Object = Script;
	bool bDefaultTree = false;
	// The first subobject uses a colon, subsequent outers use dots. Resolve
	// each token under its exact outer, never through redirects or global search.
	int32 Begin = Separator + 1;
	for (int32 Index = Begin; Index <= Path.Len(); ++Index)
	{
		if (Index != Path.Len() && Path[Index] != TEXT('.') && Path[Index] != TEXT(':'))
		{
			continue;
		}
		const int32 Length = Index - Begin;
		if (!Length || Length >= NAME_SIZE)
		{
			return nullptr;
		}
		const FName Name(*Path.Mid(Begin, Length), FNAME_Find);
		UObject* Outer = Object;
		Object = Name.IsNone() ? nullptr : FindObjectFast<UObject>(Outer, Name);
		if (!IsValid(Object) || Object->GetOuter() != Outer || !Object->HasAnyFlags(RF_Public) ||
		    Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad | RF_BeginDestroyed | RF_FinishDestroyed |
		                        RF_NewerVersionExists) ||
		    Object->IsA<UObjectRedirector>())
		{
			return nullptr;
		}
		if (Object->HasAnyFlags(RF_ClassDefaultObject))
		{
			if (!IsNativeDefault(*Object, Script))
			{
				return nullptr;
			}
			bDefaultTree = true;
		}
		else if (bDefaultTree)
		{
			if (!Object->HasAnyFlags(RF_DefaultSubObject | RF_ArchetypeObject) ||
			    !IsNativeDeclaration(Object->GetClass()))
			{
				return nullptr;
			}
		}
		else if (const auto* Class = Cast<UClass>(Object))
		{
			if (!IsNativeDeclaration(Class))
			{
				return nullptr;
			}
		}
		else if (const auto* Function = Cast<UFunction>(Object))
		{
			if (Function->HasAnyFunctionFlags(FUNC_EditorOnly) ||
			    (Function->HasAnyFunctionFlags(FUNC_Native) && !Function->GetNativeFunc()))
			{
				return nullptr;
			}
		}
		Begin = Index + 1;
	}
	// A cooked game's FName pool can display Abs as abs. The exact
	// outer chain above proves identity. Check separators and numeric
	// suffixes without requiring the editor's display casing.
	return Object->GetPathName().Equals(Path, ESearchCase::IgnoreCase) ? Object : nullptr;
}

EPackageStoreEntryStatus IoStorePackageStatus(FPackageStore& Store, FName Name)
{
	FPackageStoreEntry Entry;
	const FPackageId Id = FPackageId::FromName(Name);
	const auto Status = Store.GetPackageStoreEntry(Id, Name, Entry);
	if (Status == EPackageStoreEntryStatus::Ok &&
	    !FIoDispatcher::Get().DoesChunkExist(CreateIoChunkId(Id.Value(), 0, EIoChunkType::ExportBundleData)))
	{
		// An indexed package without its bytes must never fall back to a loose file.
		return EPackageStoreEntryStatus::NotInstalled;
	}
	return Status;
}

#if WITH_EDITOR && PLATFORM_WINDOWS
// AsyncLoading2 can resolve named Zen imports through the editor's loose package loader.
// Never trigger an asset load during admission or accept an in-memory package created by a tool.
bool HasEditorHostImport(FName Name)
{
	if (FPlatformProperties::RequiresCookedData() || !GAllowCookedDataInEditorBuilds ||
	    !FAsyncLoadingThreadSettings::Get().bLooseFileLoadingEnabled)
	{
		return false;
	}
	FPackagePath Requested;
	if (!FPackagePath::TryFromPackageName(Name, Requested) || !Requested.IsMountedPath())
	{
		return false;
	}
	const UPackage* Loaded = FindObjectFast<UPackage>(nullptr, Name);
	if (IsValid(Loaded) && Loaded->CanBeImported() && Loaded->GetPackageId() == FPackageId::FromName(Name) &&
	    !Loaded->HasAnyPackageFlags(PKG_InMemoryOnly | PKG_PlayInEditor | PKG_EditorOnly | PKG_Cooked) &&
	    !Loaded->HasAnyFlags(RF_Transient | RF_NeedLoad | RF_NeedPostLoad | RF_BeginDestroyed | RF_FinishDestroyed) &&
	    Loaded->GetLoadedPath().IsMountedPath() && Loaded->GetLoadedPath().GetPackageFName() == Name &&
	    Loaded->IsFullyLoaded())
	{
		return true;
	}

	// The registry can remember a removed file. Require the resolved header to still exist.
	using ELocation = FPackageName::EPackageLocationFilter;
	FPackagePath Resolved;
	return FPackageName::DoesPackageExistEx(Requested, ELocation::FileSystem, true, &Resolved) ==
	           ELocation::FileSystem &&
	       Resolved.GetPackageFName() == Name && IPackageResourceManager::Get().FileSize(Resolved) > 0;
}
#endif

bool HasIoStoreHostImport(FName Name)
{
	if (!FIoDispatcher::IsInitialized())
	{
		return false;
	}
	{
		FPackageStore& Store = FPackageStore::Get();
		FPackageStoreReadScope Scope(Store);
		const auto Status = IoStorePackageStatus(Store, Name);
		if (Status != EPackageStoreEntryStatus::Missing)
		{
			return Status == EPackageStoreEntryStatus::Ok;
		}
#if WITH_EDITOR && PLATFORM_WINDOWS
		// A package store redirect discards the import name before UE looks up loose files.
		FName Source;
		FPackageId Destination;
		if (Store.GetPackageRedirectInfo(FPackageId::FromName(Name), Source, Destination))
		{
			return false;
		}
#endif
	}
#if WITH_EDITOR && PLATFORM_WINDOWS
	// Package paths and the asset registry may query the package store themselves.
	return HasEditorHostImport(Name);
#else
	return false;
#endif
}

// A graph export can establish a class as an asset, never as a Mod receiver.
// An SDK behavior requires a manifest entry and an actual compiled parent.
// The executor separately checks the loaded class and all callback signatures.
bool IsPortableClass(const FPreparedPackage& Content, const FAssetData& Asset, const FString& Generated,
                     const FString& Root, bool bImplementation)
{
	const FGeneratedClassBinding* Binding = Content.GeneratedClasses.Find(Generated);
	if (!Binding || !Generated.StartsWith(Root, ESearchCase::CaseSensitive))
	{
		return false;
	}
	FString Parent, Native;
	if (!Asset.GetTagValue(FBlueprintTags::ParentClassPath, Parent))
	{
		return false;
	}
	Parent = FPackageName::ExportTextPathToObjectPath(Parent);
	// A tag may describe a parent, but cannot substitute another imported
	// class for the graph's actual superclass.
	if (!Parent.Equals(Binding->Parent, ESearchCase::CaseSensitive))
	{
		return false;
	}
	Native = Asset.GetTagValue(FBlueprintTags::NativeParentClassPath, Native)
	             ? FPackageName::ExportTextPathToObjectPath(Native)
	             : Parent;
	const UClass* NativeClass = Cast<UClass>(ResolveScriptObject(Native));
	if (!IsNativeDeclaration(NativeClass))
	{
		return false;
	}
	if (bImplementation || Parent.StartsWith(TEXT("/Script/")))
	{
		return Parent.Equals(Native, ESearchCase::CaseSensitive) && Content.ScriptObjects.Contains(Parent);
	}
	const auto& Validator = IModLoaderModule::Get().ValidateGeneratedClass();
	if (Validator.IsBound() && !Validator.Execute(nullptr, NativeClass))
	{
		return false;
	}
	// Ordinary classes can inherit another class in this graph or an
	// installed host class. A foreign Mod namespace is never a host asset.
	return Content.GeneratedClasses.Contains(Parent) ||
	       Content.HostPackages.Contains(FPackageName::ObjectPathToPackageName(Parent));
}

bool PrepareRegistry(const FPreparedPackage& Content, const FMountPlan& Plan, FLoadResult& Result,
                     FAssetRegistryState& State)
{
	if (!Content.bPortable)
	{
		TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Plan.RegistryPath));
		FAssetRegistryLoadOptions Options;
		Options.bLoadDependencies = false;
		Options.bLoadPackageData = false;
		if (!File || File->TotalSize() <= 0 || File->TotalSize() > MaxRegistrySize || !State.Load(*File, Options) ||
		    File->IsError() || State.GetNumAssets() > MaxNativeFiles)
		{
			return Fail(Result, ELoadError::MountFailed, TEXT("The cooked asset registry is invalid or oversized."));
		}
	}
	TSet<FString> Implementations, AllowedClasses;
	for (const auto& Implementation : Result.Package.Implementations)
	{
		if (Implementation.Entry.StartsWith(TEXT("/")))
		{
			Implementations.Add(Implementation.Entry);
		}
	}
	const TSet<FString> ClassEntries = Implementations;
	AllowedClasses = Implementations;
	for (const auto& Patch : Result.Package.Extensions.Patches)
	{
		if (!Patch.ActorClass.IsNull())
		{
			AllowedClasses.Add(Patch.ActorClass.ToString());
		}
		if (!Patch.ComponentClass.IsNull())
		{
			AllowedClasses.Add(Patch.ComponentClass.ToString());
		}
	}
	bool bInvalid = false;
	State.EnumerateAllAssets(
	    [&](const FAssetData& Asset)
	    {
		    if (!Plan.Packages.Contains(Asset.PackageName))
		    {
			    bInvalid = true;
			    return;
		    }
		    const FString Package = Asset.PackageName.ToString();
		    const FString ClassName = Asset.AssetClassPath.GetAssetName().ToString();
		    FString Generated;
		    if (Asset.GetTagValue(FBlueprintTags::GeneratedClassPath, Generated))
		    {
			    Generated = FPackageName::ExportTextPathToObjectPath(Generated);
		    }
		    else if (ClassName.EndsWith(TEXT("BlueprintGeneratedClass")) || ClassName == TEXT("Blueprint") ||
		             (Content.bPortable &&
		              Content.GeneratedClasses.Contains(Package + TEXT(".") + Asset.AssetName.ToString())))
		    {
			    FString Name = Asset.AssetName.ToString();
			    if (!Name.EndsWith(TEXT("_C"), ESearchCase::CaseSensitive))
			    {
				    Name += TEXT("_C");
			    }
			    Generated = Package + TEXT(".") + Name;
		    }
		    else
		    {
			    return;
		    }
		    // Fixed targets require a declaration or patch. Portable graphs
		    // also describe ordinary generated asset classes.
		    const bool bAllowed = Content.bPortable
		                              ? IsPortableClass(Content, Asset, Generated, Result.Package.PackageRoot,
		                                                ClassEntries.Contains(Generated))
		                              : AllowedClasses.Contains(Generated);
		    if (!bAllowed ||
		        !Package.Equals(FPackageName::ObjectPathToPackageName(Generated), ESearchCase::CaseSensitive))
		    {
			    bInvalid = true;
			    return;
		    }
		    Implementations.Remove(Generated);
	    });
	if (bInvalid || !Implementations.IsEmpty())
	{
		return Fail(Result, ELoadError::InvalidContainer,
		            TEXT("Foreign asset, undeclared generated class or missing Blueprint implementation."));
	}
	return true;
}

bool VerifyMountedPackages(EBackend Backend, const FMountPlan& Plan, FLoadResult& Result)
{
	if (Backend == EBackend::IoStore)
	{
		FPackageStore& Store = FPackageStore::Get();
		FPackageStoreReadScope ReadScope(Store);
		for (FName Name : Plan.Packages)
		{
			if (IoStorePackageStatus(Store, Name) != EPackageStoreEntryStatus::Ok)
			{
				return Fail(Result, ELoadError::MountFailed,
				            FString::Printf(TEXT("The IoStore package is not registered: %s"), *Name.ToString()));
			}
		}
		return true;
	}
	for (FName Name : Plan.Packages)
	{
		if (!FPackageName::DoesPackageExist(Name.ToString()))
		{
			return Fail(Result, ELoadError::MountFailed,
			            FString::Printf(TEXT("The mounted package is not visible: %s"), *Name.ToString()));
		}
	}
	return true;
}
} // namespace

bool HasMountedPackageStore()
{
	return FIoDispatcher::IsInitialized() && FPackageStore::Get().HasAnyBackendsMounted();
}

#if WITH_EDITOR && PLATFORM_WINDOWS
void ConfigureEditorContentBackend()
{
	const TCHAR* CommandLine = FCommandLine::Get();
	if (!GAllowCookedDataInEditorBuilds || FParse::Param(CommandLine, TEXT("NoPak")))
	{
		return;
	}

	EBackend Backend;
	FString Error;
	if (!ReadHostBackend(Backend, Error))
	{
		return;
	}
	if (Backend == EBackend::IoStore)
	{
		if (GIsEditor)
		{
			// The child selects its package loader before ModLoader starts.
			FCommandLine::AddToSubprocessCommandLine(TEXT("-UsePaks -UseIoStore"),
			                                         ECommandLineArgumentFlags::GameContexts);
		}
		return;
	}
	if (GetPakPlatform())
	{
		return;
	}

	FPlatformFileManager& Files = FPlatformFileManager::Get();
	IPlatformFile* PakFile = Files.GetPlatformFile(FPakPlatformFile::GetTypeName());
	if (PakFile && PakFile->Initialize(&Files.GetPlatformFile(), CommandLine))
	{
		PakFile->InitializeNewAsyncIO();
		Files.SetPlatformFile(*PakFile);
	}
}
#endif

static bool CheckBackend(EBackend Backend, const FPakPlatformFile* Platform, FLoadResult& Result)
{
	const bool bCookedHost = FPlatformProperties::RequiresCookedData();
	if (!bCookedHost && (!PLATFORM_WINDOWS || !GAllowCookedDataInEditorBuilds))
	{
		return Fail(Result, ELoadError::BackendUnavailable,
		            TEXT("Editor builds require Windows and Allow Cooked Content in the Editor to mount cooked Mods."));
	}
	if (!Platform)
	{
		return Fail(Result, ELoadError::BackendUnavailable,
		            bCookedHost ? TEXT("Mod loading requires a cooked host with Pak support.")
		                        : TEXT("Launch with -UsePaks for Pak or -UsePaks -UseIoStore for IoStore."));
	}
	bool bUsesIoStore = HasMountedPackageStore();
#if WITH_EDITOR && PLATFORM_WINDOWS && !UE_FORCE_USE_IOSTORE
	if (!bCookedHost && bUsesIoStore)
	{
		// The editor also mounts the loose-file LinkerLoad backend. Match the
		// conditions that initialize the IoStore file backend in FPakPlatformFile.
		const FString GlobalToc = FPaths::ProjectContentDir() / TEXT("Paks/global.utoc");
		bUsesIoStore = FParse::Param(FCommandLine::Get(), TEXT("UseIoStore")) ||
		               FPlatformFileManager::Get().GetPlatformFile().FileExists(*GlobalToc);
	}
#endif
	if (bUsesIoStore != (Backend == EBackend::IoStore))
	{
		return Fail(Result, ELoadError::BackendUnavailable,
		            bCookedHost ? TEXT("The configured backend does not match the cooked host.")
		                        : TEXT("The configured backend does not match the editor build. Use -UsePaks for Pak "
		                               "or -UsePaks -UseIoStore for IoStore."));
	}
	return true;
}

bool ValidatePortableImports(const FPreparedPackage& Package, FLoadResult& Result, FPreparationBudget Budget)
{
	check(IsInGameThread());
	for (const auto& Symbol : Package.ScriptObjects)
	{
		if (Budget.IsExpired())
		{
			return Fail(Result, ELoadError::TimedOut, TEXT("The host symbol lookup timed out."));
		}
		const UObject* Object = ResolveScriptObject(Symbol.Key);
		if (!Object)
		{
			return Fail(Result, ELoadError::Incompatible, TEXT("Missing compiled host symbol: ") + Symbol.Key);
		}
		if (!Object->GetClass()->GetPathName().Equals(Symbol.Value, ESearchCase::IgnoreCase))
		{
			return Fail(Result, ELoadError::Incompatible, TEXT("Mismatched host symbol type: ") + Symbol.Key);
		}
	}
	TMultiMap<FString, const FModImplementation*> Entries;
	for (const auto& Implementation : Result.Package.Implementations)
	{
		if (Implementation.Entry.StartsWith(TEXT("/")))
		{
			Entries.Add(Implementation.Entry, &Implementation);
		}
	}
	const auto& Validator = IModLoaderModule::Get().ValidateGeneratedClass();
	for (const auto& Generated : Package.GeneratedClasses)
	{
		if (Budget.IsExpired())
		{
			return Fail(Result, ELoadError::TimedOut, TEXT("The generated class lookup timed out."));
		}
		const UClass* Type = Cast<UClass>(ResolveScriptObject(Generated.Value.Metaclass));
		if (!IsNativeDeclaration(Type) || !Type->IsChildOf(UBlueprintGeneratedClass::StaticClass()))
		{
			return Fail(Result, ELoadError::Incompatible, TEXT("Invalid Blueprint metaclass: ") + Generated.Key);
		}
		// Check graph exports even when they have no registry asset.
		// A manifest entry must extend the published SDK parent directly.
		const FString& ParentPath = Generated.Value.Parent;
		if (!ParentPath.StartsWith(TEXT("/Script/"), ESearchCase::CaseSensitive))
		{
			if (Entries.Contains(Generated.Key) || Entries.Contains(ParentPath) ||
			    (!Package.GeneratedClasses.Contains(ParentPath) &&
			     !Package.HostPackages.Contains(FPackageName::ObjectPathToPackageName(ParentPath))))
			{
				return Fail(Result, ELoadError::Incompatible, TEXT("Invalid generated class parent: ") + Generated.Key);
			}
			continue;
		}
		const UClass* Parent = Cast<UClass>(ResolveScriptObject(ParentPath));
		if (!IsNativeDeclaration(Parent) || !Package.ScriptObjects.Contains(ParentPath))
		{
			return Fail(Result, ELoadError::Incompatible, TEXT("Invalid generated class parent: ") + Generated.Key);
		}
		auto Entry = Entries.CreateConstKeyIterator(Generated.Key);
		if (!Entry && Validator.IsBound() && !Validator.Execute(nullptr, Parent))
		{
			return Fail(Result, ELoadError::Incompatible, TEXT("Undeclared SDK implementation: ") + Generated.Key);
		}
		for (; Entry; ++Entry)
		{
			if (!Entry.Value()->Entry.Equals(Generated.Key, ESearchCase::CaseSensitive) || !Validator.IsBound() ||
			    !Validator.Execute(Entry.Value(), Parent))
			{
				return Fail(Result, ELoadError::Incompatible,
				            TEXT("Invalid SDK implementation parent: ") + Generated.Key);
			}
		}
	}

	for (const FString& Path : Package.HostPackages)
	{
		if (Budget.IsExpired())
		{
			return Fail(Result, ELoadError::TimedOut, TEXT("The host content lookup timed out."));
		}
		FGuid Id;
		const bool bMod = Path.Len() > 37 && Path.StartsWith(TEXT("/Mod_")) && Path[37] == TEXT('/') &&
		                  FGuid::ParseExact(Path.Mid(5, 32), EGuidFormats::Digits, Id);
		if (bMod || Path.Len() >= NAME_SIZE || Path.StartsWith(TEXT("/Script/")) ||
		    FPackageName::IsMemoryPackage(Path) || FPackageName::IsTempPackage(Path) ||
		    !FPackageName::IsValidLongPackageName(Path, true))
		{
			return Fail(Result, ELoadError::Incompatible, TEXT("Invalid installed package dependency: ") + Path);
		}
		const bool bFound = Package.Backend == EBackend::IoStore ? HasIoStoreHostImport(FName(*Path))
		                                                         : FPackageName::DoesPackageExist(Path);
		if (!bFound)
		{
			return Fail(Result, ELoadError::Incompatible, TEXT("Missing installed package dependency: ") + Path);
		}
		if (const auto* Imports = Package.HostObjectImports.Find(Path))
		{
			if (!ValidateHostObjectImports(Path, *Imports, Package.Backend, Result, Budget))
			{
				return false;
			}
		}
	}
	return true;
}

bool PublishRegistries(TConstArrayView<FMountedResources*> Registrations, FString& Error)
{
	check(IsInGameThread());
	FAssetRegistryModule* Module = nullptr;
	for (FMountedResources* Record : Registrations)
	{
		if (!Record->PendingRegistry)
		{
			continue;
		}
		if (!Module)
		{
			Module = FModuleManager::LoadModulePtr<FAssetRegistryModule>(TEXT("AssetRegistry"));
			if (!Module)
			{
				Error = TEXT("The runtime asset registry is unavailable.");
				return false;
			}
		}
		Module->Get().AppendState(*Record->PendingRegistry);
		Record->PendingRegistry.Reset();
	}
	return true;
}

static bool ValidateContent(const FPreparedPackage& Package, const FMountPlan& Plan, FLoadResult& Result)
{
	if (!Package.Containers.IsEmpty() && Plan.RegistryPath.IsEmpty())
	{
		return Fail(Result, ELoadError::InvalidContainer, TEXT("A cooked target requires its asset registry."));
	}
	if (Plan.Packages.IsEmpty() && (!Package.Containers.IsEmpty() || Result.Package.ProgramFiles.IsEmpty()))
	{
		return Fail(Result, ELoadError::InvalidContainer, TEXT("The mod contains no cooked packages."));
	}
	for (FName Name : Plan.Packages)
	{
		if (FindPackage(nullptr, *Name.ToString()))
		{
			return Fail(Result, ELoadError::Conflict,
			            FString::Printf(TEXT("A package with the mod's name is already loaded: %s"), *Name.ToString()));
		}
	}
	if (Package.bPortable)
	{
		// Every graph-defined class must remain inside the admitted namespace
		// even when its export does not produce a standalone registry asset.
		for (const auto& Binding : Package.GeneratedClasses)
		{
			const FString& Generated = Binding.Key;
			const FString Owner = FPackageName::ObjectPathToPackageName(Generated);
			if (!Generated.StartsWith(Result.Package.PackageRoot, ESearchCase::CaseSensitive) ||
			    !Generated.EndsWith(TEXT("_C"), ESearchCase::CaseSensitive) || Owner.Len() >= NAME_SIZE ||
			    !Plan.Packages.Contains(FName(*Owner)))
			{
				return Fail(Result, ELoadError::InvalidContainer,
				            TEXT("A generated class is outside the prepared Mod packages: ") + Generated);
			}
		}
	}
	auto CheckAsset = [&](const FSoftObjectPath& Asset)
	{
		return Asset.IsNull() || Plan.Packages.Contains(FName(*Asset.GetLongPackageName())) ||
		       Fail(Result, ELoadError::InvalidContainer,
		            FString::Printf(TEXT("A declared extension asset was not cooked: %s"), *Asset.ToString()));
	};
	for (const auto& Content : Result.Package.Extensions.Content)
	{
		if (!CheckAsset(Content.Asset))
		{
			return false;
		}
	}
	for (const auto& Patch : Result.Package.Extensions.Patches)
	{
		if (!CheckAsset(Patch.ActorClass) || !CheckAsset(Patch.ComponentClass) || !CheckAsset(Patch.DataAsset))
		{
			return false;
		}
	}
	for (const FModImplementation& Implementation : Result.Package.Implementations)
	{
		if (Implementation.Entry.StartsWith(TEXT("/")) &&
		    ((Package.bPortable && !Package.GeneratedClasses.Contains(Implementation.Entry)) ||
		     !Plan.Packages.Contains(FName(*FPackageName::ObjectPathToPackageName(Implementation.Entry)))))
		{
			return Fail(Result, ELoadError::InvalidContainer,
			            TEXT("A declared Blueprint package was not cooked: ") + Implementation.Entry);
		}
	}
	return true;
}

static bool InspectPrepared(const FPreparedPackage& Package, FLoadResult& Result, FMountPlan& Plan,
                            FPreparationBudget Budget)
{
	if (Package.Containers.IsEmpty())
	{
		return ValidateContent(Package, Plan, Result);
	}
	FPakPlatformFile* Platform = GetPakPlatform();
	if (!CheckBackend(Package.Backend, Platform, Result))
	{
		return false;
	}
	if (FPackageName::MountPointExists(Result.Package.PackageRoot))
	{
		return Fail(Result, ELoadError::Conflict, TEXT("The cooked package root is already registered."));
	}
	for (const FNativeContainer& Staged : Package.Containers)
	{
		if (Budget.IsExpired())
		{
			return Fail(Result, ELoadError::TimedOut, TEXT("The Mod container inspection timed out."));
		}
#if PLATFORM_ANDROID || PLATFORM_IOS
		FNativeContainer Container;
		if (!ResolveMobileContainer(Staged, Container, Result))
		{
			return false;
		}
#else
		const FNativeContainer& Container = Staged;
#endif
		FContainerMount& Mount = Plan.Containers.AddDefaulted_GetRef();
		if (!InspectPak(Package, Container, Platform->GetLowerLevel(), Plan, Mount, Result) ||
		    (!Container.TocPath.IsEmpty() && !InspectIoStore(Package, Container, Plan, Mount, Result)))
		{
			return false;
		}
	}
	if (!ValidateContent(Package, Plan, Result))
	{
		return false;
	}
	if (Package.bPortable)
	{
		if (!Plan.Registry)
		{
			return Fail(Result, ELoadError::InvalidContainer, TEXT("The portable registry is missing."));
		}
		return PrepareRegistry(Package, Plan, Result, *Plan.Registry);
	}
	return true;
}

FString PrepareMountPlans(TConstArrayView<int32> Order, TArrayView<FPackageLoad> Loads, FPreparationBudget Budget,
                          TArray<TSharedPtr<FMountPlan>>& Plans)
{
	check(IsInGameThread());
	Plans.SetNum(Loads.Num());
	TSet<FIoChunkId> Reserved;
	for (const int32 Index : Order)
	{
		auto& Load = Loads[Index];
		auto& Result = Load.Result;
		if (Budget.IsExpired())
		{
			Fail(Result, ELoadError::TimedOut, TEXT("Mod content preparation expired before inspection."));
			return Result.Package.ModId + TEXT(": ") + Result.Detail;
		}
		auto Plan = MakeShared<FMountPlan>();
		if (!InspectPrepared(Load.Prepared, Result, *Plan, Budget))
		{
			return Result.Package.ModId + TEXT(": ") + Result.Detail;
		}
		for (const auto& Chunk : Plan->IoChunks)
		{
			bool bAlreadyPresent = false;
			Reserved.Add(Chunk, &bAlreadyPresent);
			if (bAlreadyPresent)
			{
				Fail(Result, ELoadError::Conflict, TEXT("The selected Mods contain the same IoStore chunk."));
				return Result.Package.ModId + TEXT(": ") + Result.Detail;
			}
		}
		Plan->IoChunks.Empty();
		Plan->FilePaths.Empty();
		Plans[Index] = Plan;
	}
	return {};
}

bool MountPrepared(const FPreparedPackage& Package, const FMountPlan& Plan, FLoadResult& Result,
                   FMountedResources& Resources, FPreparationBudget Budget)
{
	check(IsInGameThread());
	if (Budget.IsExpired())
	{
		return Fail(Result, ELoadError::TimedOut, TEXT("Mod content preparation expired before mounting."));
	}
	if (Package.Containers.IsEmpty())
	{
		return true;
	}
	FPakPlatformFile* Platform = GetPakPlatform();
	if (!CheckBackend(Package.Backend, Platform, Result))
	{
		return false;
	}
	if (FPackageName::MountPointExists(Result.Package.PackageRoot))
	{
		return Fail(Result, ELoadError::Conflict, TEXT("The cooked package root is already registered."));
	}
	const FString ContentDirectory = FPaths::Combine(Package.StageRoot, Package.ContentRelativePath);
	int32 MountedCount = 0;
	bool bCommitted = false;
	bool bShaderOpened = false;
	FPackageName::RegisterMountPoint(Result.Package.PackageRoot, ContentDirectory);
	ON_SCOPE_EXIT
	{
		if (!bCommitted && Result.Error != ELoadError::RestartRequired)
		{
			if (bShaderOpened)
			{
				FShaderCodeLibrary::CloseLibrary(Package.PluginName);
			}
			bool bRolledBack = true;
			for (int32 Index = MountedCount - 1; Index >= 0; --Index)
			{
				const FContainerMount& Container = Plan.Containers[Index];
				bRolledBack = UnmountContainer(*Platform, Container.PakPath, Container.HeaderChunk) && bRolledBack;
			}
			if (bRolledBack)
			{
				FPackageName::UnRegisterMountPoint(Result.Package.PackageRoot, ContentDirectory);
			}
			else
			{
				Fail(Result, ELoadError::RestartRequired, TEXT("A partial container mount could not be rolled back."));
			}
		}
	};
	for (const FContainerMount& Container : Plan.Containers)
	{
		if (Budget.IsExpired())
		{
			return Fail(Result, ELoadError::TimedOut, TEXT("Mod preparation expired during container mounting."));
		}
		FPakMountArgs Args;
		Args.PakFilename = *Container.PakPath;
		Args.Path = *Container.VirtualMountPoint;
		Args.MountOptions.MountFlags = FPakMountOptions::EMountFlags::ReportDecryptionFailure;
		if (!Container.HeaderChunk.IsValid())
		{
			Args.MountOptions.MountFlags |= FPakMountOptions::EMountFlags::SkipContainerFile;
		}
		FIoStatus Status;
		if (!Platform->Mount(Args, &Status))
		{
			return Fail(Result, ELoadError::MountFailed, Status.ToString());
		}
		++MountedCount;
		if (Container.HeaderChunk.IsValid() && !FIoDispatcher::Get().DoesChunkExist(Container.HeaderChunk))
		{
			return Fail(Result, ELoadError::MountFailed, TEXT("The associated IoStore container is not visible."));
		}
	}
	if (!VerifyMountedPackages(Package.Backend, Plan, Result))
	{
		return false;
	}
	auto State = Plan.Registry;
	if (!Package.bPortable)
	{
		State = MakeShared<FAssetRegistryState>();
		if (!PrepareRegistry(Package, Plan, Result, *State))
		{
			return false;
		}
	}
	if (Plan.bHasShaderLibrary && FApp::CanEverRender())
	{
		bShaderOpened = FShaderCodeLibrary::OpenLibrary(Package.PluginName, ContentDirectory);
		if (!bShaderOpened)
		{
			return Fail(Result, ELoadError::MountFailed, TEXT("The mod's cooked shader library could not be opened."));
		}
	}
	// Keep registry changes private until every dependency has mounted.
	// A later failure can now unwind this mount without publishing stale tags.
	Resources.PendingRegistry = State;
	Result.Package.PackageNames = Plan.Packages.Array();
	Result.Package.PackageNames.Sort(FNameLexicalLess());
	Resources.ContentDirectory = ContentDirectory;
	if (bShaderOpened)
	{
		Resources.ShaderLibrary = Package.PluginName;
	}
	for (const FContainerMount& Container : Plan.Containers)
	{
		Resources.Containers.Add({Container.PakPath, Container.HeaderChunk});
	}
	bCommitted = true;
	return true;
}

bool ReleaseModPackages(TConstArrayView<FName> PackageNames, FString& Reason)
{
	FlushAsyncLoading();
	TArray<UPackage*> LoadedPackages;
	for (FName Name : PackageNames)
	{
		if (UPackage* Package = FindPackage(nullptr, *Name.ToString()))
		{
			LoadedPackages.Add(Package);
		}
	}
	if (!LoadedPackages.IsEmpty())
	{
#if WITH_EDITOR
		for (UPackage* Package : LoadedPackages)
		{
			if (const UWorld* World = UWorld::FindWorldInPackage(Package); World && World->bIsWorldInitialized)
			{
				Reason = FString::Printf(TEXT("A mod world is still active: %s"), *Package->GetName());
				return false;
			}
		}

		// RATIONALE: The Editor unload helper would fully load split cooked
		// exports. Temporarily clear Standalone so unreferenced objects can
		// be collected, then restore the flag on survivors.
		TArray<TWeakObjectPtr<UObject>> StandaloneObjects;
		auto ClearStandalone = [&StandaloneObjects](UObject* Object)
		{
			if (Object->HasAnyFlags(RF_Standalone))
			{
				StandaloneObjects.Add(Object);
				Object->ClearFlags(RF_Standalone);
			}
		};
		for (UPackage* Package : LoadedPackages)
		{
			ClearStandalone(Package);
			ForEachObjectWithOuter(Package, ClearStandalone);
		}
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
		for (const TWeakObjectPtr<UObject>& Reference : StandaloneObjects)
		{
			if (UObject* Object = Reference.Get())
			{
				Object->SetFlags(RF_Standalone);
			}
		}
#else
		CollectGarbage(RF_NoFlags, true);
#endif
		for (FName Name : PackageNames)
		{
			if (FindPackage(nullptr, *Name.ToString()))
			{
				Reason = FString::Printf(TEXT("A mod package is still referenced: %s"), *Name.ToString());
				return false;
			}
		}
	}
	FlushRenderingCommands();
	return true;
}

bool UnmountPackage(const FMountedPackage& Package, const FMountedResources& Resources)
{
	if (Resources.ContentDirectory.IsEmpty())
	{
		return true;
	}
	FPakPlatformFile* Platform = GetPakPlatform();
	if (!Platform)
	{
		return false;
	}
	if (!Resources.ShaderLibrary.IsEmpty())
	{
		FShaderCodeLibrary::CloseLibrary(Resources.ShaderLibrary);
	}
	bool bUnmounted = true;
	for (int32 Index = Resources.Containers.Num() - 1; Index >= 0; --Index)
	{
		const FMountedContainer& Container = Resources.Containers[Index];
		bUnmounted = UnmountContainer(*Platform, Container.PakPath, Container.HeaderChunk) && bUnmounted;
	}
	if (bUnmounted)
	{
		FPackageName::UnRegisterMountPoint(Package.PackageRoot, Resources.ContentDirectory);
	}
	return bUnmounted;
}
} // namespace Mod::Loader::Private
