// Copyright (c) 2026 Nelaric Contributors
/** @file InstallationStorage.cpp
 * @brief Stages complete packages and their provenance on the destination
 * volume before publication.
 */
#include "InstallationStorage.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformProperties.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "ModArchiveInspection.h"
#include "ModFileSource.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/UniquePtr.h"

namespace Mod::Management::Private
{
namespace
{
constexpr TCHAR PackageFile[] = TEXT("Package.mod");
constexpr TCHAR PartialFile[] = TEXT("Package.mod.partial");
constexpr TCHAR ReceiptFile[] = TEXT("Source.json");
constexpr int32 MaxReceiptBytes = 64 * 1024;

FString LocalModsDirectory()
{
	// Preserve the loader's desktop placement paths, including loose v5 packages in editor builds.
#if PLATFORM_ANDROID || PLATFORM_IOS
	return FPaths::GetPath(IO::ModStorageDirectory()) / TEXT("Mods");
#else
	if (!FPlatformProperties::RequiresCookedData())
	{
		return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Binaries") /
		                                         FPlatformProcess::GetBinariesSubdirectory() / TEXT("Mods"));
	}
#if PLATFORM_MAC
	return FPaths::ConvertRelativePathToFull(
	    FPaths::Combine(FPlatformProcess::UserSettingsDir(), FApp::GetProjectName(), TEXT("Mods")));
#else
	return FPaths::ConvertRelativePathToFull(FPaths::GetPath(FPlatformProcess::ExecutablePath()) / TEXT("Mods"));
#endif
#endif
}

FString GuidDirectory(const FGuid& Guid)
{
	return Guid.ToString(EGuidFormats::Digits).ToLower();
}

FString VersionDirectory(const FString& Installed, const FModInstallation& Package)
{
	return Installed / GuidDirectory(Package.Guid) / Package.Version;
}

bool IsVersionDirectory(const FString& Name)
{
	// Directory names are untrusted until a loader-inspected archive confirms the exact version.
	if (Name.IsEmpty() || Name.Len() > 64 || Name.StartsWith(TEXT(".")) || Name.EndsWith(TEXT(".")))
	{
		return false;
	}
	for (const TCHAR Character : Name)
	{
		if (Character != TEXT('.') && (Character < TEXT('0') || Character > TEXT('9')))
		{
			return false;
		}
	}
	return true;
}

bool IsLink(const FString& Path)
{
	return IPlatformFile::GetPlatformPhysical().IsSymlink(*Path) == ESymlinkResult::Symlink;
}

bool EnsureDirectory(const FString& Directory)
{
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	return !Directory.IsEmpty() && !IsLink(Directory) && Files.CreateDirectoryTree(*Directory) &&
	       Files.DirectoryExists(*Directory) && !IsLink(Directory);
}

bool IsPlainFile(const FString& Path)
{
	return !IsLink(Path) && IPlatformFile::GetPlatformPhysical().FileExists(*Path);
}

bool IsWorkspaceName(const FString& Name)
{
	FGuid Id;
	return Name.Len() == 40 && (Name.EndsWith(TEXT(".partial")) || Name.EndsWith(TEXT(".removed"))) &&
	       FGuid::ParseExact(Name.Left(32), EGuidFormats::Digits, Id);
}

/** @brief Removes only transaction artifacts. Never recurse into foreign
 * files or nested directories.
 */
void Reclaim(const FString& Transactions, const FString& Directory)
{
	if (!FPaths::GetPath(Directory).Equals(Transactions, ESearchCase::CaseSensitive) ||
	    !IsWorkspaceName(FPaths::GetCleanFilename(Directory)) || IsLink(Transactions) || IsLink(Directory))
	{
		return;
	}
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	for (const TCHAR* Name : {PartialFile, PackageFile, ReceiptFile})
	{
		const FString Path = Directory / Name;
		if (IsPlainFile(Path))
		{
			Files.DeleteFile(*Path);
		}
	}
	Files.DeleteDirectory(*Directory);
}

bool WriteReceipt(const FString& Directory, const FModInstallation& Package)
{
	TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("guid"), GuidDirectory(Package.Guid));
	Json->SetStringField(TEXT("version"), Package.Version);
	Json->SetStringField(TEXT("archiveSha256"), Package.ArchiveSha256);
	Json->SetStringField(TEXT("provider"), Package.Provider.IsNone() ? FString() : Package.Provider.ToString());
	Json->SetStringField(TEXT("itemId"), Package.ItemId);
	FString Text;
	if (!FJsonSerializer::Serialize(Json, TJsonWriterFactory<>::Create(&Text)))
	{
		return false;
	}
	const FTCHARToUTF8 Bytes(*Text);
	const FString Path = Directory / ReceiptFile;
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	if (Bytes.Length() > MaxReceiptBytes || IsLink(Path) || Files.FileExists(*Path))
	{
		return false;
	}
	TUniquePtr<IFileHandle> File(Files.OpenWrite(*Path));
	return File && File->Write(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length()) && File->Flush();
}

/** @brief Reads bounded metadata. The archive supplies identity and version,
 * never the receipt.
 */
bool RestoreSource(FModInstallation& Package)
{
	const FString Path = FPaths::GetPath(Package.Path) / ReceiptFile;
	if (!IsPlainFile(Path))
	{
		return false;
	}
	TUniquePtr<IFileHandle> File(IPlatformFile::GetPlatformPhysical().OpenRead(*Path));
	const int64 Size = File ? File->Size() : 0;
	if (Size <= 0 || Size > MaxReceiptBytes)
	{
		return false;
	}
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(Size));
	if (!File->Read(Bytes.GetData(), Size) || Bytes.Contains(0))
	{
		return false;
	}
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	TSharedPtr<FJsonObject> Json;
	FString Guid, Version, Provider, ItemId, Digest;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Text.Length(), Text.Get())), Json) ||
	    !Json || !Json->TryGetStringField(TEXT("guid"), Guid) || Guid != GuidDirectory(Package.Guid) ||
	    !Json->TryGetStringField(TEXT("version"), Version) || Version != Package.Version ||
	    (Json->HasField(TEXT("archiveSha256")) &&
	     (!Json->TryGetStringField(TEXT("archiveSha256"), Digest) || Digest != Package.ArchiveSha256)) ||
	    !Json->TryGetStringField(TEXT("provider"), Provider) || Provider.Len() >= NAME_SIZE ||
	    !Json->TryGetStringField(TEXT("itemId"), ItemId) || Provider.IsEmpty() != ItemId.IsEmpty())
	{
		return false;
	}
	Package.Provider = FName(*Provider);
	Package.ItemId = MoveTemp(ItemId);
	Package.bManaged = true;
	return Package.Provider.IsNone() == Package.ItemId.IsEmpty();
}

bool MatchesSource(const FModInstallation& Package, const FString& Archive)
{
	FModInstallation Actual = Package;
	Actual.Path = Archive;
	return RestoreSource(Actual) && Actual.Provider == Package.Provider &&
	       Actual.ItemId.Equals(Package.ItemId, ESearchCase::CaseSensitive);
}

const TCHAR* InspectionCategory(Loader::ELoadError Error)
{
	using Loader::ELoadError;
	switch (Error)
	{
	case ELoadError::Incompatible:
		return TEXT("Incompatible");
	case ELoadError::InvalidArchive:
		return TEXT("InvalidArchive");
	case ELoadError::InputUnavailable:
		return TEXT("InputUnavailable");
	case ELoadError::IntegrityFailure:
		return TEXT("IntegrityFailure");
	case ELoadError::LimitExceeded:
		return TEXT("LimitExceeded");
	case ELoadError::TimedOut:
		return TEXT("TimedOut");
	default:
		return TEXT("InspectionFailed");
	}
}

Loader::ELoadError InspectPackage(const FString& Path, FModInstallation& Package, FString& Error)
{
	const Loader::FLoadResult Result = Loader::InspectArchive(Path);
	if (!Result.IsSuccess())
	{
		Error = Result.Detail.IsEmpty() ? TEXT("The mod archive could not be inspected.") : Result.Detail;
		return Result.Error;
	}
	const Loader::FMountedPackage& Archive = Result.Package;
	Package.Guid = Archive.Guid;
	Package.ArchiveSha256 = Archive.ArchiveSha256;
	Package.ModId = Archive.ModId;
	Package.Name = Archive.DisplayName.IsEmpty() ? Archive.ModId : Archive.DisplayName;
	Package.Version = Archive.Version;
	Package.bNative = false;
	Package.Path = Path;
	Package.Size = IPlatformFile::GetPlatformPhysical().FileSize(*Path);
	if (Package.Size <= 0)
	{
		Error = TEXT("The inspected archive is no longer readable.");
		return Loader::ELoadError::InputUnavailable;
	}
	return Loader::ELoadError::None;
}
} // namespace

FInstallationStorage::FInstallationStorage()
    : PlacementDirectory(LocalModsDirectory()), Root(IO::ModStorageDirectory()), Installed(Root / TEXT("Installed")),
      Transactions(Root / TEXT(".transactions"))
{
}

void FInstallationStorage::Recover() const
{
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	if (Root.IsEmpty() || IsLink(Root) || IsLink(Transactions) || !Files.DirectoryExists(*Transactions))
	{
		return;
	}
	TArray<FString> Abandoned;
	Files.IterateDirectory(*Transactions,
	                       [&Abandoned](const TCHAR* Path, bool bDirectory)
	                       {
		                       if (bDirectory && IsWorkspaceName(FPaths::GetCleanFilename(Path)))
		                       {
			                       Abandoned.Emplace(Path);
		                       }
		                       return true;
	                       });
	for (const FString& Path : Abandoned)
	{
		Reclaim(Transactions, Path);
	}
}

bool FInstallationStorage::PreparePlacementDirectory() const
{
	return EnsureDirectory(PlacementDirectory);
}

bool FInstallationStorage::Enumerate(bool bManaged, TArray<FString>& OutPaths) const
{
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	const FString& Directory = bManaged ? Installed : PlacementDirectory;
	if (Directory.IsEmpty() || (bManaged && (Root.IsEmpty() || IsLink(Root))) || IsLink(Directory) ||
	    !Files.DirectoryExists(*Directory))
	{
		return true;
	}
	if (!bManaged)
	{
		return Files.IterateDirectory(*Directory,
		                              [&OutPaths](const TCHAR* Path, bool bDirectory)
		                              {
			                              if (!bDirectory &&
			                                  FPaths::GetExtension(Path).Equals(TEXT("mod"), ESearchCase::IgnoreCase) &&
			                                  !IsLink(Path))
			                              {
				                              OutPaths.Emplace(Path);
			                              }
			                              return true;
		                              });
	}

	TArray<FString> Ids;
	if (!Files.IterateDirectory(*Installed,
	                            [&Ids](const TCHAR* Path, bool bDirectory)
	                            {
		                            FGuid Guid;
		                            const FString Id = FPaths::GetCleanFilename(Path);
		                            if (bDirectory && FGuid::ParseExact(Id, EGuidFormats::Digits, Guid) &&
		                                Guid.IsValid() && Id.Equals(GuidDirectory(Guid), ESearchCase::CaseSensitive) &&
		                                !IsLink(Path))
		                            {
			                            Ids.Emplace(Path);
		                            }
		                            return true;
	                            }))
	{
		return false;
	}
	for (const FString& Id : Ids)
	{
		const bool bComplete = Files.IterateDirectory(
		    *Id,
		    [&OutPaths](const TCHAR* Path, bool bDirectory)
		    {
			    if (bDirectory && IsVersionDirectory(FPaths::GetCleanFilename(Path)) && !IsLink(Path))
			    {
				    const FString Archive = FPaths::Combine(Path, PackageFile);
				    // A missing receipt must be diagnosed and must invalidate any previous installation.
				    if (IsPlainFile(Archive))
				    {
					    OutPaths.Add(Archive);
				    }
			    }
			    return true;
		    });
		if (!bComplete)
		{
			return false;
		}
	}
	return true;
}

FFileStatData FInstallationStorage::ReceiptStamp(const FString& Path)
{
	const FString Receipt = FPaths::GetPath(Path) / ReceiptFile;
	return IsPlainFile(Receipt) ? IPlatformFile::GetPlatformPhysical().GetStatData(*Receipt) : FFileStatData();
}

bool FInstallationStorage::ReadPackage(const FString& Path, bool bManaged, FModInstallation& OutPackage,
                                       FInspectionFailure& Failure) const
{
	FModInstallation Package;
	FString Detail;
	const Loader::ELoadError Error = InspectPackage(Path, Package, Detail);
	if (Error != Loader::ELoadError::None)
	{
		Failure.Detail = FString::Printf(TEXT("[%s] %s"), InspectionCategory(Error), *Detail);
		Failure.bIncompatible = Error == Loader::ELoadError::Incompatible;
		return false;
	}
	if (bManaged)
	{
		if (!Package.Guid.IsValid() ||
		    !Path.Equals(VersionDirectory(Installed, Package) / PackageFile, ESearchCase::CaseSensitive))
		{
			Failure.Detail =
			    TEXT("[InvalidInstallation] The managed path does not match the package GUID and version.");
			return false;
		}
		if (!RestoreSource(Package))
		{
			Failure.Detail =
			    TEXT("[InvalidReceipt] Source.json is missing, unreadable or inconsistent with the archive.");
			return false;
		}
	}
	OutPackage = MoveTemp(Package);
	return true;
}

FPreparedInstallation FInstallationStorage::Prepare(const FInstallRequest& Request) const
{
	FPreparedInstallation Prepared;
	FImportProgress& Progress = *Request.Progress;
	if (Progress.bCancelled.Load())
	{
		Prepared.Error = TEXT("Installation cancelled.");
		return Prepared;
	}

	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	const FString Workspace = Transactions / (GuidDirectory(FGuid::NewGuid()) + TEXT(".partial"));
	if (!EnsureDirectory(Root) || !EnsureDirectory(Transactions) || IsLink(Workspace) ||
	    Files.DirectoryExists(*Workspace) || !Files.CreateDirectory(*Workspace))
	{
		Prepared.Error = TEXT("Could not create a private mod installation directory.");
		return Prepared;
	}
	Prepared.Workspace = Workspace;
	const FString Partial = Workspace / PartialFile;
	const auto Report = [&Progress](int64 Copied, int64 Total)
	{
		Progress.Total.Store(Total);
		Progress.Copied.Store(Copied);
		return !Progress.bCancelled.Load();
	};
	if (!IO::CopyModSource(Request.Source, Partial, Report, Prepared.Error))
	{
		if (Prepared.Error.IsEmpty())
		{
			Prepared.Error = TEXT("Could not copy the mod source.");
		}
		return Prepared;
	}

	FModInstallation& Package = Prepared.Package;
	if (Progress.bCancelled.Load())
	{
		Prepared.Error = TEXT("Installation cancelled.");
		return Prepared;
	}
	const FFileStatData Before = Files.GetStatData(*Partial);
	if (!Before.bIsValid || Before.bIsDirectory || IsLink(Workspace) || IsLink(Partial))
	{
		Prepared.Error = TEXT("The private mod copy is unavailable.");
		return Prepared;
	}
	Prepared.Modified = Before.ModificationTime;
	if (InspectPackage(Partial, Package, Prepared.Error) != Loader::ELoadError::None)
	{
		return Prepared;
	}
	if (!Package.Guid.IsValid())
	{
		Prepared.Error = TEXT("Managed installation requires a GUID. Place legacy v5 archives directly in Mods.");
		return Prepared;
	}
	// Archive validity and the suitability of a version as a physical path component are separate constraints.
	if (!IsVersionDirectory(Package.Version) || Package.Size != Before.FileSize)
	{
		Prepared.Error = TEXT("The copied package changed during inspection or has an invalid version directory.");
		return Prepared;
	}
	Package.Provider = Request.Provider;
	Package.ItemId = Request.ItemId;
	Package.bManaged = true;
	Package.Path = VersionDirectory(Installed, Package) / PackageFile;
	if (!WriteReceipt(Workspace, Package) || !Files.MoveFile(*(Workspace / PackageFile), *Partial))
	{
		Prepared.Error = TEXT("Could not finalize the staged mod package and its source record.");
	}
	return Prepared;
}

bool FInstallationStorage::Commit(FPreparedInstallation& Prepared) const
{
	const FModInstallation& Package = Prepared.Package;
	const FString& Workspace = Prepared.Workspace;
	const FString Staged = Workspace / PackageFile;
	const FString Destination = FPaths::GetPath(Package.Path);
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	// The worker handed this directory to the game thread. Recheck physical boundaries after that handoff.
	const FFileStatData Stamp = Files.GetStatData(*Staged);
	if (IsLink(Root) || IsLink(Transactions) || IsLink(Workspace) || IsLink(Staged) || !Stamp.bIsValid ||
	    Stamp.bIsDirectory || Stamp.FileSize != Package.Size || Stamp.ModificationTime != Prepared.Modified ||
	    !MatchesSource(Package, Staged) || !EnsureDirectory(Installed) ||
	    !EnsureDirectory(FPaths::GetPath(Destination)))
	{
		Prepared.Error = TEXT("The installation workspace or destination is unavailable.");
		return false;
	}
	if (Files.DirectoryExists(*Destination) || Files.FileExists(*Destination) || IsLink(Destination))
	{
		Prepared.Error = TEXT("The destination for this mod version already exists.");
		return false;
	}
	// Both directories are on the storage volume. There is no fallback to an observable partial copy.
	if (!Files.MoveFile(*Destination, *Workspace))
	{
		Prepared.Error = TEXT("Could not atomically publish the installed mod.");
		return false;
	}
	Prepared.Workspace.Reset();
	return true;
}

void FInstallationStorage::Discard(const FPreparedInstallation& Prepared) const
{
	if (!Prepared.Workspace.IsEmpty() && !IsLink(Root))
	{
		Reclaim(Transactions, Prepared.Workspace);
	}
}

bool FInstallationStorage::Retire(const FModInstallation& Package, FString& Error) const
{
	const FString Directory = VersionDirectory(Installed, Package);
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	// A snapshot can outlive a directory replacement. Do not follow a substituted path or retire a user's files.
	if (!Package.bManaged || !Package.Guid.IsValid() || !IsVersionDirectory(Package.Version) ||
	    !Package.Path.Equals(Directory / PackageFile, ESearchCase::CaseSensitive) || IsLink(Root) ||
	    IsLink(Installed) || IsLink(FPaths::GetPath(Directory)) || IsLink(Directory) || !IsPlainFile(Package.Path) ||
	    Files.FileSize(*Package.Path) != Package.Size || !MatchesSource(Package, Package.Path))
	{
		Error = TEXT("The installed package or its ownership record changed. Refresh the inventory.");
		return false;
	}

	const bool bOwned = Files.IterateDirectory(*Directory,
	                                           [](const TCHAR* Path, bool bDirectory)
	                                           {
		                                           const FString Name = FPaths::GetCleanFilename(Path);
		                                           return !bDirectory && !IsLink(Path) &&
		                                                  (Name.Equals(PackageFile, ESearchCase::CaseSensitive) ||
		                                                   Name.Equals(ReceiptFile, ESearchCase::CaseSensitive));
	                                           });
	if (!bOwned)
	{
		Error = TEXT("The installed version contains unexpected files or could not be read.");
		return false;
	}

	const FString Retired = Transactions / (GuidDirectory(FGuid::NewGuid()) + TEXT(".removed"));
	if (!EnsureDirectory(Transactions) || IsLink(Retired) || Files.DirectoryExists(*Retired) ||
	    !Files.MoveFile(*Retired, *Directory))
	{
		Error = TEXT("The installed version is still in use or could not be retired.");
		return false;
	}
	// The rename commits removal. A locked file can be reclaimed during the next startup.
	Reclaim(Transactions, Retired);
	return true;
}
} // namespace Mod::Management::Private
