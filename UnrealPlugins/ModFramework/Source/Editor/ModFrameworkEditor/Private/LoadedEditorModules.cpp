// Copyright (c) 2026 Nelaric Contributors
#include "LoadedEditorModules.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Serialization/Archive.h"

#include <filesystem>

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#elif PLATFORM_LINUX
#include <link.h>
#elif PLATFORM_MAC
#include <libkern/OSByteOrder.h>
#include <mach-o/dyld.h>
#include <mach-o/fat.h>
#endif

namespace Mod::FrameworkEditor
{
namespace
{
bool SameModuleFile(const FString& Left, const FString& Right)
{
	if (Left.IsEmpty() || Right.IsEmpty())
	{
		return false;
	}
	const FString LeftPath = FPaths::ConvertRelativePathToFull(Left);
	const FString RightPath = FPaths::ConvertRelativePathToFull(Right);
	std::error_code Error;
#if PLATFORM_WINDOWS
	return std::filesystem::equivalent(*LeftPath, *RightPath, Error);
#else
	return std::filesystem::equivalent(TCHAR_TO_UTF8(*LeftPath), TCHAR_TO_UTF8(*RightPath), Error);
#endif
}

#if PLATFORM_WINDOWS
TArrayView<const uint8> ImageId(const uint8* Image)
{
	const auto* Dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(Image);
	if (!Dos || Dos->e_magic != IMAGE_DOS_SIGNATURE || Dos->e_lfanew <= 0 || Dos->e_lfanew >= 4096)
	{
		return {};
	}
	const auto* Nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(Image + Dos->e_lfanew);
	if (Nt->Signature != IMAGE_NT_SIGNATURE)
	{
		return {};
	}
	const auto& Directory = Nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
	const uint32 ImageSize = Nt->OptionalHeader.SizeOfImage;
	if (!Directory.VirtualAddress || Directory.VirtualAddress > ImageSize ||
	    Directory.Size > ImageSize - Directory.VirtualAddress)
	{
		return {};
	}
	const auto* Debug = reinterpret_cast<const IMAGE_DEBUG_DIRECTORY*>(Image + Directory.VirtualAddress);
	for (uint32 Index = 0; Index < Directory.Size / sizeof(*Debug); ++Index)
	{
		const auto& Entry = Debug[Index];
		constexpr uint32 CodeViewIdSize = 24; // RSDS, GUID, age.
		if (Entry.Type == IMAGE_DEBUG_TYPE_CODEVIEW && Entry.AddressOfRawData && Entry.SizeOfData >= CodeViewIdSize &&
		    ImageSize >= CodeViewIdSize && Entry.AddressOfRawData <= ImageSize - CodeViewIdSize &&
		    FMemory::Memcmp(Image + Entry.AddressOfRawData, "RSDS", 4) == 0)
		{
			return MakeArrayView(Image + Entry.AddressOfRawData, CodeViewIdSize);
		}
	}
	return {};
}

bool ImageMatches(FString LoadedPath, FString DiskPath)
{
	FPaths::MakePlatformFilename(LoadedPath);
	FPaths::MakePlatformFilename(DiskPath);
	const auto Loaded = ImageId(reinterpret_cast<const uint8*>(::GetModuleHandleW(*LoadedPath)));
	if (Loaded.IsEmpty())
	{
		return false;
	}
	const HANDLE File = ::CreateFileW(*DiskPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
	                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (File == INVALID_HANDLE_VALUE)
	{
		return false;
	}
	// A non-executable mapping reads PE RVAs without running the module loader.
	const HANDLE Mapping = ::CreateFileMappingW(File, nullptr, PAGE_READONLY | SEC_IMAGE_NO_EXECUTE, 0, 0, nullptr);
	::CloseHandle(File);
	if (!Mapping)
	{
		return false;
	}
	const auto* DiskImage = static_cast<const uint8*>(::MapViewOfFile(Mapping, FILE_MAP_READ, 0, 0, 0));
	const auto Disk = ImageId(DiskImage);
	const bool bMatches =
	    Loaded.Num() == Disk.Num() && FMemory::Memcmp(Loaded.GetData(), Disk.GetData(), Loaded.Num()) == 0;
	if (DiskImage)
	{
		::UnmapViewOfFile(DiskImage);
	}
	::CloseHandle(Mapping);
	return bMatches;
}

#elif PLATFORM_LINUX
TArray<uint8> BuildId(const uint8* Notes, uint64 Size)
{
	while (Size >= sizeof(ElfW(Nhdr)))
	{
		ElfW(Nhdr) Header;
		FMemory::Memcpy(&Header, Notes, sizeof(Header));
		const uint64 NameSize = Align(static_cast<uint64>(Header.n_namesz), 4);
		const uint64 DataSize = Align(static_cast<uint64>(Header.n_descsz), 4);
		const uint64 Length = sizeof(Header) + NameSize + DataSize;
		if (Length > Size)
		{
			break;
		}
		const uint8* Name = Notes + sizeof(Header);
		if (Header.n_type == NT_GNU_BUILD_ID && Header.n_namesz == 4 && FMemory::Memcmp(Name, "GNU", 4) == 0 &&
		    Header.n_descsz > 0 && Header.n_descsz <= 64)
		{
			return TArray<uint8>(Name + NameSize, Header.n_descsz);
		}
		Notes += Length;
		Size -= Length;
	}
	return {};
}

bool ImageMatches(const FString& LoadedPath, const FString& DiskPath)
{
	struct FSearch
	{
		const FString& Path;
		TArray<uint8> Id;
	} Search{LoadedPath, {}};
	dl_iterate_phdr(
	    [](dl_phdr_info* Image, size_t, void* User)
	    {
		    auto& Result = *static_cast<FSearch*>(User);
		    const FString ImagePath = UTF8_TO_TCHAR(Image->dlpi_name);
		    if (!FPaths::IsSamePath(ImagePath, Result.Path) && !SameModuleFile(ImagePath, Result.Path))
		    {
			    return 0;
		    }
		    for (int32 Index = 0; Index < Image->dlpi_phnum; ++Index)
		    {
			    const auto& Segment = Image->dlpi_phdr[Index];
			    if (Segment.p_type == PT_NOTE)
			    {
				    Result.Id =
				        BuildId(reinterpret_cast<const uint8*>(Image->dlpi_addr + Segment.p_vaddr), Segment.p_filesz);
				    if (!Result.Id.IsEmpty())
				    {
					    break;
				    }
			    }
		    }
		    return 1;
	    },
	    &Search);
	TUniquePtr<FArchive> Disk(IFileManager::Get().CreateFileReader(*DiskPath));
	ElfW(Ehdr) Header{};
	if (Search.Id.IsEmpty() || !Disk || Disk->TotalSize() < static_cast<int64>(sizeof(Header)))
	{
		return false;
	}
	Disk->Serialize(&Header, sizeof(Header));
	if (FMemory::Memcmp(Header.e_ident, ELFMAG, SELFMAG) != 0 || Header.e_phentsize != sizeof(ElfW(Phdr)) ||
	    Header.e_phoff + Header.e_phnum * sizeof(ElfW(Phdr)) > static_cast<uint64>(Disk->TotalSize()))
	{
		return false;
	}
	for (int32 Index = 0; Index < Header.e_phnum; ++Index)
	{
		ElfW(Phdr) Segment;
		Disk->Seek(Header.e_phoff + Index * sizeof(Segment));
		Disk->Serialize(&Segment, sizeof(Segment));
		if (Segment.p_type == PT_NOTE && Segment.p_filesz < 1024 * 1024 &&
		    Segment.p_offset + Segment.p_filesz <= static_cast<uint64>(Disk->TotalSize()))
		{
			TArray<uint8> Notes;
			Notes.SetNumUninitialized(static_cast<int32>(Segment.p_filesz));
			Disk->Seek(Segment.p_offset);
			Disk->Serialize(Notes.GetData(), Notes.Num());
			if (!Disk->IsError() && BuildId(Notes.GetData(), Notes.Num()) == Search.Id)
			{
				return true;
			}
		}
	}
	return false;
}

#elif PLATFORM_MAC
TArrayView<const uint8> ImageId(const uint8* Commands, uint32 Size, uint32 Count)
{
	for (uint32 Index = 0; Index < Count && Size >= sizeof(load_command); ++Index)
	{
		const auto* Command = reinterpret_cast<const load_command*>(Commands);
		if (Command->cmdsize < sizeof(load_command) || Command->cmdsize > Size)
		{
			break;
		}
		if (Command->cmd == LC_UUID && Command->cmdsize >= sizeof(uuid_command))
		{
			return MakeArrayView(reinterpret_cast<const uuid_command*>(Command)->uuid, 16);
		}
		Size -= Command->cmdsize;
		Commands += Command->cmdsize;
	}
	return {};
}

bool ImageMatches(const FString& LoadedPath, const FString& DiskPath)
{
	const mach_header_64* Image = nullptr;
	for (uint32 Index = 0; Index < _dyld_image_count(); ++Index)
	{
		const FString ImagePath = UTF8_TO_TCHAR(_dyld_get_image_name(Index));
		if (FPaths::IsSamePath(ImagePath, LoadedPath) || SameModuleFile(ImagePath, LoadedPath))
		{
			Image = reinterpret_cast<const mach_header_64*>(_dyld_get_image_header(Index));
			break;
		}
	}
	TUniquePtr<FArchive> Disk(IFileManager::Get().CreateFileReader(*DiskPath));
	if (!Image || Image->magic != MH_MAGIC_64 || !Disk ||
	    Disk->TotalSize() < static_cast<int64>(sizeof(mach_header_64)))
	{
		return false;
	}
	int64 Offset = 0;
	fat_header Fat;
	Disk->Serialize(&Fat, sizeof(Fat));
	if (OSSwapBigToHostInt32(Fat.magic) == FAT_MAGIC || OSSwapBigToHostInt32(Fat.magic) == FAT_MAGIC_64)
	{
		const bool bWide = OSSwapBigToHostInt32(Fat.magic) == FAT_MAGIC_64;
		const uint32 Count = OSSwapBigToHostInt32(Fat.nfat_arch);
		if (Count > 128 || Disk->TotalSize() < static_cast<int64>(sizeof(Fat) + Count * (bWide ? sizeof(fat_arch_64)
		                                                                                       : sizeof(fat_arch))))
		{
			return false;
		}
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			fat_arch_64 Arch{};
			if (bWide)
			{
				Disk->Serialize(&Arch, sizeof(Arch));
				Arch.offset = OSSwapBigToHostInt64(Arch.offset);
			}
			else
			{
				fat_arch Small;
				Disk->Serialize(&Small, sizeof(Small));
				Arch.cputype = Small.cputype;
				Arch.offset = OSSwapBigToHostInt32(Small.offset);
			}
			if (static_cast<cpu_type_t>(OSSwapBigToHostInt32(Arch.cputype)) == Image->cputype)
			{
				Offset = static_cast<int64>(Arch.offset);
				break;
			}
		}
	}
	mach_header_64 Header;
	if (Offset < 0 || Offset > Disk->TotalSize() - static_cast<int64>(sizeof(Header)))
	{
		return false;
	}
	Disk->Seek(Offset);
	Disk->Serialize(&Header, sizeof(Header));
	if (Header.magic != MH_MAGIC_64 || Header.sizeofcmds > 16 * 1024 * 1024 ||
	    Header.sizeofcmds > Disk->TotalSize() - Offset - static_cast<int64>(sizeof(Header)))
	{
		return false;
	}
	TArray<uint8> Commands;
	Commands.SetNumUninitialized(Header.sizeofcmds);
	Disk->Serialize(Commands.GetData(), Commands.Num());
	const auto Loaded = ImageId(reinterpret_cast<const uint8*>(Image + 1), Image->sizeofcmds, Image->ncmds);
	const auto OnDisk = ImageId(Commands.GetData(), Commands.Num(), Header.ncmds);
	return !Disk->IsError() && !Loaded.IsEmpty() && Loaded.Num() == OnDisk.Num() &&
	       FMemory::Memcmp(Loaded.GetData(), OnDisk.GetData(), Loaded.Num()) == 0;
}
#endif
} // namespace

bool CheckLoadedEditorModules(const FJsonObject& Expected, const FString& Engine, bool bReloaded, FString& OutReason)
{
#if IS_MONOLITHIC
	OutReason = TEXT("Interactive SDK extraction requires a modular Editor.");
	return false;
#else
	auto& Manager = FModuleManager::Get();
	if (bReloaded || Manager.HasAnyOverridenModuleFilename())
	{
		OutReason = TEXT("The Editor has reloaded or patched modules since it started.");
		return false;
	}
	TArray<FModuleStatus> Loaded;
	Manager.QueryModules(Loaded);
	for (const auto& Module : Loaded)
	{
		if (Module.bIsLoaded && !Module.FilePath.IsEmpty() && !FPaths::IsUnderDirectory(Module.FilePath, Engine) &&
		    !Expected.HasField(Module.Name))
		{
			OutReason = FString::Printf(TEXT("No Editor receipt entry for loaded module %s."), *Module.Name);
			return false;
		}
	}
	for (const auto& [Name, Value] : Expected.Values)
	{
		const FName ModuleName(*Name);
		FString OnDisk;
		if (!Value->TryGetString(OnDisk) || OnDisk.IsEmpty())
		{
			OutReason = TEXT("The task contains an invalid module manifest.");
			return false;
		}
		if (!Manager.IsModuleLoaded(ModuleName))
		{
			continue;
		}
		const FString LoadedPath = FPaths::ConvertRelativePathToFull(Manager.GetModuleFilename(ModuleName));
		if (!SameModuleFile(LoadedPath, OnDisk) || !ImageMatches(LoadedPath, OnDisk))
		{
			OutReason = FString::Printf(TEXT("Loaded image identity differs from the UBT binary for %s."), *Name);
			return false;
		}
	}
	return true;
#endif
}
} // namespace Mod::FrameworkEditor
