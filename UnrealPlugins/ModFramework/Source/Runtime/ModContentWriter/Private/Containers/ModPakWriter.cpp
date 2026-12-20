// Copyright (c) 2026 Nelaric Contributors
/** @file ModPakWriter.cpp
 * @brief ModContentWriter layout and native Pak v11 index serialization.
 */
#include "ModPakWriter.h"

#include "IPlatformFilePak.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "ModPortableContent.h"
#include "Serialization/MemoryWriter.h"

namespace ModContent
{
namespace
{
// Match the mount limits. Bound the complete artifact before writing to a
// 32-bit FMemoryWriter, which treats an oversize write as a fatal error.
constexpr int32 MaxPakFiles = 262144;
constexpr int64 MaxPakBytes = 1024ll * 1024 * 1024;
constexpr int64 MaxPakIndexBytes = 64ll * 1024 * 1024;
constexpr int32 ModPakVersion = FPakInfo::PakFile_Version_Fnv64BugFix;
// All target platforms can map data at this granularity.
constexpr int32 PakMappedAlignment = 64 * 1024;

/// An index record with a borrowed payload and a precomputed file offset.
struct FPlannedPakFile
{
	FPakEntryPair Entry;
	TConstArrayView<uint8> Bytes;
};

bool IsPakPluginRoot(const FString& Root)
{
	FString Project, Digits;
	FGuid Id;
	return IsSafePath(Root) && Root.Split(TEXT("/Plugins/Mod_"), &Project, &Digits, ESearchCase::CaseSensitive) &&
	       !Project.IsEmpty() && !Project.Contains(TEXT("/")) && FGuid::ParseExact(Digits, EGuidFormats::Digits, Id) &&
	       Id.IsValid() && Digits.Equals(Id.ToString(EGuidFormats::DigitsLower), ESearchCase::CaseSensitive);
}

bool IsPakContentPath(const FString& Path, const FString& Plugin, TSet<FString>& Packages)
{
	if (!Path.StartsWith(TEXT("Content/"), ESearchCase::CaseSensitive))
	{
		return false;
	}
	const FString Extension = FPaths::GetExtension(Path);
	if (Extension == TEXT("uasset") || Extension == TEXT("umap"))
	{
		const FString Name = TEXT("/") + Plugin + TEXT("/") + FPaths::ChangeExtension(Path.Mid(8), TEXT(""));
		if (!FPackageName::IsValidTextForLongPackageName(Name) || Packages.Contains(Name))
		{
			return false;
		}
		Packages.Add(Name);
		return true;
	}
	return Extension == TEXT("uexp") || Extension == TEXT("ubulk") || Extension == TEXT("uptnl") ||
	       Extension == TEXT("ushaderbytecode") || Extension == TEXT("ushadercode") || Extension == TEXT("metalmap") ||
	       Extension == TEXT("metallib") || Extension == TEXT("ufont");
}

bool PlanPakFiles(const FString& PluginRoot, TConstArrayView<FPakInput> Files, TArray<FPlannedPakFile>& Plan,
                  int64& IndexOffset, FString& Error)
{
	if (!IsPakPluginRoot(PluginRoot) || Files.IsEmpty() || Files.Num() > MaxPakFiles)
	{
		Error = TEXT("Invalid Mod Pak mount point or file count.");
		return false;
	}

	const FString Plugin = FPaths::GetCleanFilename(PluginRoot);
	TSet<FString> Names, Directories, Packages;
	// A directory record starts with its name length and entry count.
	// Account for the root separately and bound UTF-16 storage even when
	// a TCHAR may represent a complete surrogate pair.
	constexpr int64 MaxCharacterBytes = sizeof(TCHAR) > 2 ? 4 : 2;
	int64 NameBytes = 16;
	for (const FPakInput& File : Files)
	{
		const FString& Path = File.RelativePath;
		const bool bRegistry = Path.Equals(TEXT("AssetRegistry.bin"), ESearchCase::CaseSensitive);
		if (File.Bytes.IsEmpty() || File.Bytes.Num() > MaxPakBytes || Path.Len() > 512 ||
		    !IsSafePath(PluginRoot / Path) || Names.Contains(Path) || Directories.Contains(Path) ||
		    (bRegistry ? File.Bytes.Num() > MaxPakIndexBytes : !IsPakContentPath(Path, Plugin, Packages)))
		{
			Error = TEXT("Invalid or conflicting Mod Pak entry: ") + Path.Left(512);
			return false;
		}
		Names.Add(Path);

		// A short pathname can generate many directory records. Bound their
		// aggregate before allocating the native index. UE folds case in each
		// directory, so a second spelling could change the observed path.
		NameBytes += 12 + MaxCharacterBytes * FPaths::GetCleanFilename(Path).Len();
		FString Parent = FPaths::GetPath(Path);
		while (!Parent.IsEmpty())
		{
			if (const FString* Known = Directories.Find(Parent))
			{
				if (!Known->Equals(Parent, ESearchCase::CaseSensitive))
				{
					Error = TEXT("Inconsistent directory spelling in Mod Pak: ") + Parent;
					return false;
				}
				break;
			}
			if (Names.Contains(Parent) || Directories.Num() >= MaxPakFiles)
			{
				Error = TEXT("Invalid or excessive Mod Pak directory tree.");
				return false;
			}
			Directories.Add(Parent);
			NameBytes += 12 + MaxCharacterBytes * Parent.Len();
			Parent = FPaths::GetPath(Parent);
		}
		if (NameBytes > MaxPakIndexBytes)
		{
			Error = TEXT("Mod Pak directory index exceeds its size limit.");
			return false;
		}
		FPlannedPakFile& Planned = Plan.AddDefaulted_GetRef();
		Planned.Entry.Filename = Path;
		Planned.Bytes = File.Bytes;
	}
	if (!Names.Contains(TEXT("AssetRegistry.bin")))
	{
		Error = TEXT("Missing Mod Pak asset registry.");
		return false;
	}

	Plan.Sort([](const FPlannedPakFile& A, const FPlannedPakFile& B)
	          { return A.Entry.Filename.Compare(B.Entry.Filename, ESearchCase::CaseSensitive) < 0; });
	IndexOffset = 0;
	for (FPlannedPakFile& Planned : Plan)
	{
		FPakEntry& Info = Planned.Entry.Info;
		Info.Size = Info.UncompressedSize = Planned.Bytes.Num();
		const int64 HeaderSize = Info.GetSerializedSize(ModPakVersion);
		if (Planned.Entry.Filename.EndsWith(TEXT(".m.ubulk")))
		{
			// Align the mapped data, excluding the preceding Pak entry header.
			IndexOffset = Align(IndexOffset + HeaderSize, PakMappedAlignment) - HeaderSize;
		}
		Info.Offset = IndexOffset;
		IndexOffset += HeaderSize + Info.Size;
		if (IndexOffset > MaxPakBytes)
		{
			Error = TEXT("Mod Pak payload exceeds its size limit.");
			return false;
		}
	}
	return true;
}

bool BuildPakIndex(TArray<FPlannedPakFile>& Plan, FString Mount, FPakInfo& Footer, TArray<uint8>& Primary,
                   TArray<uint8>& Directory)
{
	// Supply only a full directory. With both indexes present Shipping
	// may prune filenames, which the loader needs to enforce the Mod root.
	int32 Cursor = 0;
	auto Next = [&]() -> FPakEntryPair& { return Plan[Cursor++].Entry; };
	FPakFile::FDirectoryIndex Paths;
	TArray<uint8> Encoded;
	TArray<FPakEntry> Unencoded;
	int32 Count = 0;
	int32 Deleted = 0;
	FPakFile::EncodePakEntriesIntoIndex(Plan.Num(), Next, TEXT("Content.pak"), Footer, Mount, Count, Deleted, nullptr,
	                                    &Paths, nullptr, Encoded, Unencoded, nullptr, Footer.Version);
	if (Count != Plan.Num() || Deleted != 0 || !Unencoded.IsEmpty())
	{
		return false;
	}
	FMemoryWriter DirectoryWriter(Directory, true);
	FPakFile::SaveIndexInternal_DirectoryIndex(DirectoryWriter, Paths);
	if (DirectoryWriter.IsError() || Directory.Num() > MaxPakIndexBytes)
	{
		return false;
	}

	uint64 UnusedSeed = 0;
	bool bPathHashes = false;
	bool bFullDirectory = true;
	int64 DirectoryOffset = 0;
	int64 DirectorySize = Directory.Num();
	FSHAHash DirectoryHash = FSHA1::HashBuffer(Directory.GetData(), Directory.Num());
	int32 UnencodedCount = 0;
	FMemoryWriter Index(Primary, true);
	Index << Mount << Count << UnusedSeed << bPathHashes << bFullDirectory;
	const int64 OffsetField = Index.Tell();
	Index << DirectoryOffset << DirectorySize << DirectoryHash << Encoded << UnencodedCount;
	Footer.IndexSize = Index.Tell();
	DirectoryOffset = Footer.IndexOffset + Footer.IndexSize;
	Index.Seek(OffsetField);
	Index << DirectoryOffset;
	Footer.IndexHash = FSHA1::HashBuffer(Primary.GetData(), Primary.Num());
	return !Index.IsError() &&
	       DirectoryOffset + DirectorySize + Footer.GetSerializedSize(Footer.Version) <= MaxPakBytes;
}
} // namespace

bool WriteModPak(FArchive& Output, const FString& PluginRoot, TConstArrayView<FPakInput> Files, FString& Error)
{
	if (!Output.IsSaving() || Output.IsError() || Output.IsByteSwapping() || Output.Tell() != 0 ||
	    Output.TotalSize() > 0)
	{
		Error = TEXT("Mod Pak needs a fresh little-endian output archive.");
		return false;
	}
	FPakInfo Footer;
	Footer.Version = ModPakVersion;
	TArray<FPlannedPakFile> Plan;
	if (!PlanPakFiles(PluginRoot, Files, Plan, Footer.IndexOffset, Error))
	{
		return false;
	}
	TArray<uint8> Primary, Directory;
	if (!BuildPakIndex(Plan, TEXT("../../../") + PluginRoot + TEXT("/"), Footer, Primary, Directory))
	{
		Error = TEXT("Mod Pak index cannot be encoded within the artifact limits.");
		return false;
	}

	constexpr int64 PadBlockSize = 4096;
	uint8 Zeros[PadBlockSize]{};
	for (FPlannedPakFile& Planned : Plan)
	{
		FPakEntry& Entry = Planned.Entry.Info;
		const int64 Padding = Entry.Offset - Output.Tell();
		if (Padding < 0 || Padding >= PakMappedAlignment)
		{
			Error = TEXT("Mod Pak file offset disagrees with its planned position.");
			return false;
		}
		for (int64 Pad = Padding; Pad > 0; Pad -= PadBlockSize)
		{
			Output.Serialize(Zeros, FMath::Min(Pad, PadBlockSize));
		}
		// Only the index holds absolute offsets. Each payload header carries
		// the SHA-1 required by the native Pak integrity checker.
		Entry.Offset = 0;
		FSHA1::HashBuffer(Planned.Bytes.GetData(), Planned.Bytes.Num(), Entry.Hash);
		Entry.Serialize(Output, Footer.Version);
		Output.Serialize(const_cast<uint8*>(Planned.Bytes.GetData()), Planned.Bytes.Num());
		if (Output.IsError())
		{
			Error = TEXT("Could not write Mod Pak file: ") + Planned.Entry.Filename;
			return false;
		}
	}
	if (Output.Tell() != Footer.IndexOffset)
	{
		Error = TEXT("Mod Pak payload did not match its planned size.");
		return false;
	}
	Output.Serialize(Primary.GetData(), Primary.Num());
	Output.Serialize(Directory.GetData(), Directory.Num());
	Footer.Serialize(Output, Footer.Version);
	const int64 Size =
	    Footer.IndexOffset + Footer.IndexSize + Directory.Num() + Footer.GetSerializedSize(Footer.Version);
	if (Output.IsError() || Output.Tell() != Size)
	{
		Error = TEXT("Could not write Mod Pak directory or footer.");
		return false;
	}
	return true;
}
} // namespace ModContent
