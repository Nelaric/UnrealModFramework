// Copyright (c) 2026 Nelaric Contributors
/** @file WorkshopTransfer.cpp
 * @brief Stages single-file Workshop uploads and delivers downloads without
 * replacing existing files or following a remote filename.
 */
#if UMF_WITH_STEAM_WORKSHOP
#include "WorkshopTransfer.h"

#include "Async/Async.h"
#include "HAL/PlatformFile.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#include <cstdio>

namespace Mod::Distribution::Steam
{
// The fixed name is shared by all versions. Steam receives a directory and
// synchronizes its contents, including removal of files from older updates.
static constexpr TCHAR ArchiveName[] = TEXT("Package.mod");

FWorkshopTransfer::~FWorkshopTransfer()
{
	Cancel();
	if (Worker.IsValid())
	{
		Worker.Wait();
	}

	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	if (bOwnsFile)
	{
		Files.DeleteFile(*Destination);
	}
	if (!UploadFolder.IsEmpty())
	{
		Files.DeleteDirectory(*UploadFolder);
	}
}

void FWorkshopTransfer::StageUpload(const FString& Source)
{
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ModDistribution/Steam"));
	Worker = Async(EAsyncExecution::ThreadPool,
	               [this, Source, Root]()
	               {
		               IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
		               const FString Folder = Root / FGuid::NewGuid().ToString(EGuidFormats::Digits);
		               if (!Files.CreateDirectoryTree(*Root) || Files.DirectoryExists(*Folder) ||
		                   !Files.CreateDirectory(*Folder))
		               {
			               return false;
		               }

		               UploadFolder = Folder;
		               Destination = Folder / ArchiveName;
		               return Copy(Source);
	               });
}

void FWorkshopTransfer::CopyDownload(const FString& Folder, const FString& Target)
{
	Destination = Target;
	Worker = Async(EAsyncExecution::ThreadPool,
	               [this, Folder]()
	               {
		               IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
		               const FString Source = Folder / ArchiveName;
		               if (FPaths::IsRelative(Folder) || Files.IsSymlink(*Folder) == ESymlinkResult::Symlink ||
		                   Files.IsSymlink(*Source) == ESymlinkResult::Symlink)
		               {
			               return false;
		               }
		               return Copy(Source);
	               });
}

bool FWorkshopTransfer::Copy(const FString& Source)
{
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	TUniquePtr<IFileHandle> Input(Files.OpenRead(*Source));
	if (!Input || bStop.load())
	{
		return false;
	}

	const int64 Length = Input->Size();
	if (Length <= 0 || !Files.CreateDirectoryTree(*FPaths::GetPath(Destination)))
	{
		return false;
	}
	Size.store(Length);

	// IPlatformFile::OpenWrite can truncate. Create exclusively in a single
	// operation so a concurrent request cannot replace an existing file.
	std::FILE* Output = nullptr;
#if PLATFORM_WINDOWS
	_wfopen_s(&Output, *Destination, L"wbx");
#else
	Output = std::fopen(TCHAR_TO_UTF8(*Destination), "wbx");
#endif
	if (!Output)
	{
		return false;
	}
	bOwnsFile = true;

	TArray<uint8> Block;
	Block.SetNumUninitialized(1024 * 1024);
	int64 Offset = 0;
	while (Offset < Length && !bStop.load())
	{
		const int64 Count = FMath::Min<int64>(Block.Num(), Length - Offset);
		if (!Input->Read(Block.GetData(), Count) ||
		    std::fwrite(Block.GetData(), 1, Count, Output) != static_cast<size_t>(Count))
		{
			break;
		}

		Offset += Count;
		Copied.store(Offset);
	}

	const bool bClosed = std::fclose(Output) == 0;
	return bClosed && Offset == Length && !bStop.load();
}

void FWorkshopTransfer::Cancel()
{
	bStop.store(true);
}

bool FWorkshopTransfer::IsReady() const
{
	return Worker.IsReady();
}

bool FWorkshopTransfer::Succeeded() const
{
	return Worker.Get();
}

void FWorkshopTransfer::KeepDownload()
{
	bOwnsFile = false;
}

const FString& FWorkshopTransfer::GetUploadFolder() const
{
	return UploadFolder;
}

int64 FWorkshopTransfer::GetCopied() const
{
	return Copied.load();
}

int64 FWorkshopTransfer::GetSize() const
{
	return Size.load();
}
} // namespace Mod::Distribution::Steam
#endif
