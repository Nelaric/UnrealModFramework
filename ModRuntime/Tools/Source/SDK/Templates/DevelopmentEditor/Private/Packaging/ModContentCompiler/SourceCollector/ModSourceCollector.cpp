// Copyright (c) 2026 Nelaric Contributors
/** @file ModSourceCollector.cpp
 * @brief Reads a closed migration snapshot, resolving any remaining
 * virtualized source payloads before publishing the Mod.
 */
#include "ModSourceCollector.h"

#include "Packaging/ModProjectPackage.h"
#include "Compression/CompressedBuffer.h"
#include "Containers/StringConv.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformTime.h"
#include "IO/IoHash.h"
#include "Memory/MemoryView.h"
#include "Misc/Paths.h"
#include "Virtualization/VirtualizationSystem.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#elif PLATFORM_MAC || PLATFORM_LINUX
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace Mod::Editor
{
namespace
{
using ModContent::FSourceFile;

/// Owns a pinned directory or a single regular file for one traversal step.
class FStagedEntry
{
public:
	FStagedEntry() = default;
	FStagedEntry(const FStagedEntry&) = delete;
	FStagedEntry& operator=(const FStagedEntry&) = delete;

	~FStagedEntry()
	{
#if PLATFORM_WINDOWS
		if (Handle != INVALID_HANDLE_VALUE)
		{
			::CloseHandle(Handle);
		}
#elif PLATFORM_MAC || PLATFORM_LINUX
		if (Handle >= 0)
		{
			::close(Handle);
		}
#endif
	}

	bool Open(const FStagedEntry* Parent, const FString& Path, bool bDirectory)
	{
		// Inspect the handle that supplies the bytes. Checking links before a normal open would allow
		// a path substitution between the two operations. Hold ancestors until their children close.
#if PLATFORM_WINDOWS
		FString Native = Path;
		FPaths::MakePlatformFilename(Native);
		if (!Native.StartsWith(TEXT("\\\\?\\")))
		{
			Native = Native.StartsWith(TEXT("\\\\")) ? TEXT("\\\\?\\UNC\\") + Native.Mid(2) : TEXT("\\\\?\\") + Native;
		}
		Handle = ::CreateFileW(*Native, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
		                       FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
		BY_HANDLE_FILE_INFORMATION Info{};
		if (Handle == INVALID_HANDLE_VALUE || ::GetFileType(Handle) != FILE_TYPE_DISK ||
		    !::GetFileInformationByHandle(Handle, &Info) || (Info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
		    ((Info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) != bDirectory)
		{
			return false;
		}
		Size = Info.nFileSizeLow;
		return bDirectory || (Info.nNumberOfLinks == 1 && Info.nFileSizeHigh == 0);
#elif PLATFORM_MAC || PLATFORM_LINUX
		const int Flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | (bDirectory ? O_DIRECTORY : 0);
		Handle = Parent ? ::openat(Parent->Handle, TCHAR_TO_UTF8(*FPaths::GetCleanFilename(Path)), Flags)
		                : ::open(TCHAR_TO_UTF8(*Path), Flags);
		if (Handle < 0 || ::fstat(Handle, &Initial) != 0)
		{
			return false;
		}
		Size = Initial.st_size;
		return bDirectory ? S_ISDIR(Initial.st_mode) : S_ISREG(Initial.st_mode) && Initial.st_nlink == 1;
#else
		return false;
#endif
	}

	int64 GetSize() const
	{
		return Size;
	}

	bool Read(TArray<uint8>& Bytes, double Deadline) const
	{
		int32 Offset = 0;
		while (Offset < Bytes.Num())
		{
			if (FPlatformTime::Seconds() >= Deadline)
			{
				return false;
			}
			const int32 Count = FMath::Min(1024 * 1024, Bytes.Num() - Offset);
#if PLATFORM_WINDOWS
			unsigned long Actual = 0;
			if (!::ReadFile(Handle, Bytes.GetData() + Offset, Count, &Actual, nullptr) ||
			    Actual != static_cast<unsigned long>(Count))
			{
				return false;
			}
#elif PLATFORM_MAC || PLATFORM_LINUX
			const ssize_t Actual = ::read(Handle, Bytes.GetData() + Offset, Count);
			if (Actual <= 0)
			{
				return false;
			}
#else
			return false;
#endif
#if PLATFORM_WINDOWS || PLATFORM_MAC || PLATFORM_LINUX
			Offset += static_cast<int32>(Actual);
#endif
		}
#if PLATFORM_MAC || PLATFORM_LINUX
		// POSIX permits writes to an open file. Reject revisions that changed during the snapshot.
		struct stat Final = {};
		if (::fstat(Handle, &Final) != 0 || Final.st_size != Size || Final.st_nlink != 1)
		{
			return false;
		}
#if PLATFORM_MAC
		return Initial.st_ctimespec.tv_sec == Final.st_ctimespec.tv_sec &&
		       Initial.st_ctimespec.tv_nsec == Final.st_ctimespec.tv_nsec;
#else
		return Initial.st_ctim.tv_sec == Final.st_ctim.tv_sec && Initial.st_ctim.tv_nsec == Final.st_ctim.tv_nsec;
#endif
#else
		return true;
#endif
	}

private:
	int64 Size = 0;
#if PLATFORM_WINDOWS
	HANDLE Handle = INVALID_HANDLE_VALUE;
#elif PLATFORM_MAC || PLATFORM_LINUX
	int Handle = -1;
	struct stat Initial = {};
#endif
};

/// A single inventory with one shared budget for staged files and pulls.
class FSourceSnapshot
{
public:
	explicit FSourceSnapshot(double InDeadline) : Deadline(InDeadline)
	{
	}

	bool Collect(const FProjectModStage& Stage, TArray<FSourceFile>& Files, FString& Error)
	{
		Error.Reset();
		if (!FMath::IsFinite(Deadline) || FPlatformTime::Seconds() >= Deadline || Stage.ContentDirectory.IsEmpty() ||
		    Stage.MigratedPackages.IsEmpty() || Stage.MigratedPackages.Num() > ModContent::MaxSourceFiles)
		{
			Error = TEXT("Invalid source snapshot request.");
			return false;
		}
		const FString Prefix = TEXT("/") + Stage.PluginName + TEXT("/");
		for (const auto& Pair : Stage.MigratedPackages)
		{
			if (!Pair.Value.StartsWith(Prefix, ESearchCase::CaseSensitive))
			{
				Error = TEXT("A migrated package is outside the Mod root: ") + Pair.Value;
				return false;
			}
			Pending.Add(Pair.Value.Mid(Prefix.Len()));
		}

		if (Pending.Num() != Stage.MigratedPackages.Num())
		{
			Error = TEXT("Multiple source packages map to the same migrated package.");
			return false;
		}

		const FString Root = FPaths::ConvertRelativePathToFull(Stage.ContentDirectory);
		FStagedEntry Directory;
		if (!Directory.Open(nullptr, Root, true))
		{
			Error = TEXT("Cannot open the isolated source content directory.");
			return false;
		}
		if (!VisitDirectory(Directory, Root, FString(), Error))
		{
			return false;
		}
		if (!Pending.IsEmpty())
		{
			Error = TEXT("Missing migrated source package: ") + *Pending.CreateConstIterator();
			return false;
		}

		SortEntries();
		TMap<FIoHash, uint64> Required;
		if (!ModContent::CollectVirtualPayloads(Entries, Stage.PluginName, Required, Error))
		{
			return false;
		}
		if (!Required.IsEmpty() && !PullPayloads(Required, Error))
		{
			return false;
		}
		if (FPlatformTime::Seconds() >= Deadline)
		{
			Error = TEXT("Source snapshot deadline exceeded.");
			return false;
		}
		Files = MoveTemp(Entries);
		return true;
	}

private:
	bool VisitDirectory(const FStagedEntry& Directory, const FString& Path, const FString& Relative, FString& Error)
	{
		if (++DirectoryCount > ModContent::MaxSourceFiles || FPlatformTime::Seconds() >= Deadline)
		{
			Error = TEXT("Source directory count or time limit exceeded.");
			return false;
		}
		const FString Prefix = Path / TEXT("");
		const bool bRead = IPlatformFile::GetPlatformPhysical().IterateDirectory(
		    *Path,
		    [&](const TCHAR* FullPath, bool bDirectory)
		    {
			    const FString Absolute(FullPath);
			    const FString Leaf = Absolute.Mid(Prefix.Len());
			    const FString Child = Relative.IsEmpty() ? Leaf : Relative / Leaf;
			    FStagedEntry Entry;
			    if (!Absolute.StartsWith(Prefix, ESearchCase::CaseSensitive) || Leaf.Contains(TEXT("/")) ||
			        !ModContent::IsSafePath(Child) || !Entry.Open(&Directory, Absolute, bDirectory))
			    {
				    Error = TEXT("Invalid or inaccessible source entry: ") + Child;
				    return false;
			    }
			    return bDirectory ? VisitDirectory(Entry, Absolute, Child, Error) : ReadFileEntry(Entry, Child, Error);
		    });
		if (!bRead && Error.IsEmpty())
		{
			Error = TEXT("Cannot enumerate staged content under ") + Relative;
		}
		return bRead;
	}

	bool ReadFileEntry(const FStagedEntry& Entry, const FString& Path, FString& Error)
	{
		const bool bMap = Path.EndsWith(TEXT(".umap"), ESearchCase::CaseSensitive);
		if (bMap || Path.EndsWith(TEXT(".uasset"), ESearchCase::CaseSensitive))
		{
			const FString Package = Path.LeftChop(bMap ? 5 : 7);
			const FString* Expected = Pending.Find(Package);
			if (!Expected || !Expected->Equals(Package, ESearchCase::CaseSensitive))
			{
				Error = TEXT("Unexpected migrated source package: ") + Path;
				return false;
			}
			Pending.Remove(Package);
		}
		if (!ReserveFile(Path, Entry.GetSize()) || !Entry.Read(Entries.Last().Data, Deadline))
		{
			Error = TEXT("Source file changed, cannot be read or exceeds the snapshot budget: ") + Path;
			return false;
		}
		return true;
	}

	bool ReserveFile(const FString& Path, int64 Size)
	{
		// The two length words and UTF-8 path are part of the L0 size limit.
		const int64 Overhead = 8 + FTCHARToUTF8(*Path).Length();
		if (Entries.Num() >= ModContent::MaxSourceFiles || Size <= 0 || Size > Remaining - Overhead ||
		    FPlatformTime::Seconds() >= Deadline)
		{
			return false;
		}
		Remaining -= Overhead + Size;
		FSourceFile& File = Entries.AddDefaulted_GetRef();
		File.Path = Path;
		File.Data.SetNumUninitialized(static_cast<int32>(Size));
		return true;
	}

	bool PullPayloads(const TMap<FIoHash, uint64>& Required, FString& Error)
	{
		// Migration normally rehydrates the trailer. If references remain, use the author's
		// virtualization backend now so the player never needs an editor or that backend.
		if (FPlatformTime::Seconds() >= Deadline)
		{
			Error = TEXT("Source snapshot deadline exceeded before pulling virtualized payloads.");
			return false;
		}
		auto& System = UE::Virtualization::IVirtualizationSystem::Get();
		if (!System.IsEnabled())
		{
			Error = TEXT("The migrated assets still require an unavailable virtualized source payload.");
			return false;
		}
		for (const auto& Pair : Required)
		{
			const FString Path = TEXT("VirtualizedPayloads/") + LexToString(Pair.Key).ToLower() + TEXT(".upayload");
			if (Pair.Value > ModContent::MaxSectionSize || !ReserveFile(Path, static_cast<int64>(Pair.Value)))
			{
				Error = TEXT("Cannot resolve virtualized source within the snapshot budget: ") + Path;
				return false;
			}
			const FCompressedBuffer Buffer = System.PullData(Pair.Key);
			TArray<uint8>& Bytes = Entries.Last().Data;
			if (FPlatformTime::Seconds() >= Deadline || !Buffer || Buffer.GetRawSize() != Pair.Value ||
			    Buffer.GetRawHash() != Pair.Key || !Buffer.TryDecompressTo(MakeMemoryView(Bytes)) ||
			    FIoHash::HashBuffer(Bytes.GetData(), Bytes.Num()) != Pair.Key)
			{
				Error = TEXT("Missing, invalid or expired virtualized source: ") + Path;
				return false;
			}
		}
		SortEntries();
		return true;
	}

	void SortEntries()
	{
		Entries.Sort([](const FSourceFile& A, const FSourceFile& B)
		             { return A.Path.Compare(B.Path, ESearchCase::CaseSensitive) < 0; });
	}

	const double Deadline;
	int64 Remaining = ModContent::MaxSectionSize - 12; // L0 magic, version and file count.
	int32 DirectoryCount = 0;
	TSet<FString> Pending;
	TArray<FSourceFile> Entries;
};
} // namespace

bool CollectSourceContent(const FProjectModStage& Stage, double Deadline, TArray<ModContent::FSourceFile>& Files,
                          FString& Error)
{
	return FSourceSnapshot(Deadline).Collect(Stage, Files, Error);
}
} // namespace Mod::Editor
