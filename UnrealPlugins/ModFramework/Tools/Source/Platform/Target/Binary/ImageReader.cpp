// Copyright (c) 2026 Nelaric Contributors
/** @file ImageReader.cpp
 * @brief Locates native link witnesses using executable image records.
 */
#include "ImageReader.h"

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Mod::BuildTool
{
std::string ImageReader::ReadHeader(std::ifstream& Stream, std::uint64_t Offset, std::size_t Size)
{
	if (Offset > static_cast<std::uint64_t>(std::numeric_limits<std::streamoff>::max()))
	{
		throw std::runtime_error("Binary header offset is out of range.");
	}
	Stream.seekg(static_cast<std::streamoff>(Offset));
	std::string Bytes(Size, '\0');
	Stream.read(Bytes.data(), static_cast<std::streamsize>(Size));
	if (Stream.gcount() != static_cast<std::streamsize>(Size))
	{
		throw std::runtime_error("Truncated linked binary header.");
	}
	return Bytes;
}

std::uint32_t ImageReader::Integer(std::string_view Bytes, std::size_t Offset, std::size_t Width)
{
	if (Width > 4 || Offset > Bytes.size() || Width > Bytes.size() - Offset)
	{
		throw std::runtime_error("Truncated linked binary field.");
	}
	std::uint32_t Value = 0;
	for (std::size_t Index = 0; Index < Width; ++Index)
	{
		Value |= std::uint32_t(static_cast<unsigned char>(Bytes[Offset + Index])) << (Index * 8);
	}
	return Value;
}

std::uint64_t ImageReader::WideInteger(std::string_view Bytes, std::size_t Offset)
{
	return std::uint64_t(Integer(Bytes, Offset, 4)) | (std::uint64_t(Integer(Bytes, Offset + 4, 4)) << 32);
}

void ImageReader::RequirePeExport(std::ifstream& Stream, std::uint64_t PeOffset, std::string_view Header,
                                  std::string_view Name)
{
	const auto OptionalSize = Integer(Header, 20, 2);
	const auto SectionCount = Integer(Header, 6, 2);
	if (OptionalSize < 120 || SectionCount == 0 || SectionCount > 96)
	{
		throw std::runtime_error("Invalid PE export or section table.");
	}
	const auto Optional = ReadHeader(Stream, PeOffset + 24, 120);
	const auto ExportRva = Integer(Optional, 112, 4);
	const auto ExportSize = Integer(Optional, 116, 4);
	if (Integer(Optional, 108, 4) == 0 || ExportRva == 0 || ExportSize < 40)
	{
		throw std::runtime_error("The linked PE image has no export directory.");
	}
	const auto Sections = ReadHeader(Stream, PeOffset + 24 + OptionalSize, SectionCount * 40);
	const auto ReadRva = [&](std::uint64_t Rva, std::size_t Size, bool bBounded = false, bool bCode = false)
	{
		for (std::size_t Index = 0; Index < Sections.size(); Index += 40)
		{
			const auto Base = Integer(Sections, Index + 12, 4);
			const auto RawSize = Integer(Sections, Index + 16, 4);
			if (Rva >= Base && Rva - Base < RawSize && (!bCode || (Integer(Sections, Index + 36, 4) & 0x20000000)))
			{
				const auto Available = static_cast<std::size_t>(RawSize - (Rva - Base));
				if (bBounded || Size <= Available)
				{
					return ReadHeader(Stream, Integer(Sections, Index + 20, 4) + (Rva - Base),
					                  Size <= Available ? Size : Available);
				}
			}
		}
		throw std::runtime_error("PE export RVA is outside the image's file data.");
	};
	const auto Exports = ReadRva(ExportRva, 40);
	const auto Functions = Integer(Exports, 28, 4);
	const auto Names = Integer(Exports, 32, 4);
	const auto Ordinals = Integer(Exports, 36, 4);
	std::uint64_t First = 0;
	std::uint64_t Last = Integer(Exports, 24, 4);
	while (First < Last)
	{
		const auto Index = First + (Last - First) / 2;
		const auto NameRva = Integer(ReadRva(Names + Index * 4, 4), 0, 4);
		const auto Bytes = ReadRva(NameRva, Name.size() + 1, true);
		const auto End = Bytes.find('\0');
		const auto Candidate = std::string_view(Bytes).substr(0, End);
		if (Candidate == Name && End != std::string::npos)
		{
			const auto Ordinal = Integer(ReadRva(Ordinals + Index * 2, 2), 0, 2);
			if (Ordinal < Integer(Exports, 20, 4))
			{
				const auto Address = Integer(ReadRva(Functions + std::uint64_t(Ordinal) * 4, 4), 0, 4);
				if (Address != 0 && (Address < ExportRva || Address - ExportRva >= ExportSize))
				{
					ReadRva(Address, 1, false, true);
					return;
				}
			}
			break;
		}
		if (Candidate < Name)
		{
			First = Index + 1;
		}
		else
		{
			Last = Index;
		}
	}
	throw std::runtime_error("The linked PE image does not retain the expected link witness: " + std::string(Name));
}

bool ImageReader::IsElfExecutable(std::ifstream& Stream, std::string_view Header, std::uint64_t FileSize,
                                  bool RequireAndroid)
{
	const std::uint64_t Table = WideInteger(Header, 32);
	const std::uint32_t EntrySize = Integer(Header, 54, 2);
	const std::uint32_t Count = Integer(Header, 56, 2);
	if (EntrySize < 56 || Count == 0 || Count == 0xffff || Table > FileSize || Count > (FileSize - Table) / EntrySize)
	{
		throw std::runtime_error("Invalid or unsupported ELF program header table.");
	}
	bool bExecutable = Integer(Header, 16, 2) == 2;
	bool bAndroid = false;
	for (std::uint32_t Index = 0; Index < Count; ++Index)
	{
		const std::string Segment = ReadHeader(Stream, Table + std::uint64_t(Index) * EntrySize, 56);
		const std::uint32_t Type = Integer(Segment, 0, 4);
		if (Type == 3)
		{
			bExecutable = true;
		}
		else if (Type == 4 && RequireAndroid) // PT_NOTE
		{
			const auto Offset = WideInteger(Segment, 8);
			const auto Size = WideInteger(Segment, 32);
			if (Offset > FileSize || Size > FileSize - Offset)
			{
				throw std::runtime_error("Invalid ELF note segment.");
			}
			for (std::uint64_t Position = 0; Size - Position >= 12;)
			{
				const auto Note = ReadHeader(Stream, Offset + Position, 12);
				const std::uint64_t Name = Integer(Note, 0, 4);
				const std::uint64_t Description = Integer(Note, 4, 4);
				const auto Bytes = 12 + ((Name + 3) & ~3ULL) + ((Description + 3) & ~3ULL);
				if (Bytes > Size - Position)
				{
					throw std::runtime_error("Invalid ELF note length.");
				}
				if (Name == 8 && Description >= 4 && Integer(Note, 8, 4) == 1 &&
				    ReadHeader(Stream, Offset + Position + 12, 8) == std::string("Android\0", 8))
				{
					bAndroid = true;
					break;
				}
				Position += Bytes;
			}
		}
		else if (Type == 2)
		{
			const std::uint64_t Offset = WideInteger(Segment, 8);
			const std::uint64_t Size = WideInteger(Segment, 32);
			if (Offset > FileSize || Size > FileSize - Offset || Size % 16 != 0 || Size / 16 > 65536)
			{
				throw std::runtime_error("Invalid or unsupported ELF dynamic table.");
			}
			for (std::uint64_t Position = 0; Position < Size; Position += 16)
			{
				const std::string Entry = ReadHeader(Stream, Offset + Position, 16);
				const std::uint64_t Tag = WideInteger(Entry, 0);
				if (Tag == 0)
				{
					break;
				}
				if (Tag == 0x6ffffffb && (WideInteger(Entry, 8) & 0x08000000) != 0)
				{
					bExecutable = true;
				}
			}
		}
	}
	if (RequireAndroid && !bAndroid)
	{
		throw std::runtime_error("The Game library has no Android NDK identification note.");
	}
	return bExecutable;
}

namespace
{
void RequireRange(std::uint64_t Offset, std::uint64_t Length, std::uint64_t FileSize)
{
	if (Offset > FileSize || Length > FileSize - Offset)
	{
		throw std::runtime_error("Linked symbol table exceeds the image bounds.");
	}
}

bool HasName(std::string_view Strings, std::size_t Offset, std::string_view Name)
{
	return Offset < Strings.size() && Name.size() < Strings.size() - Offset &&
	       Strings.substr(Offset, Name.size()) == Name && Strings[Offset + Name.size()] == '\0';
}
} // namespace

void ImageReader::RequireElfSymbol(std::ifstream& Stream, std::string_view Header, std::uint64_t Size,
                                   std::string_view Name, bool AllowLocal)
{
	const auto Offset = WideInteger(Header, 40);
	const auto Stride = Integer(Header, 58, 2);
	const auto Count = Integer(Header, 60, 2);
	if (Stride < 64 || Count == 0)
	{
		throw std::runtime_error("Missing ELF section headers.");
	}
	RequireRange(Offset, std::uint64_t(Count) * Stride, Size);
	for (unsigned Index = 0; Index < Count; ++Index)
	{
		const auto Section = ReadHeader(Stream, Offset + std::uint64_t(Index) * Stride, 64);
		const auto Type = Integer(Section, 4, 4);
		if (Type != 11 && Type != 2) // SHT_DYNSYM or SHT_SYMTAB
		{
			continue;
		}
		const auto Link = Integer(Section, 40, 4);
		const auto Bytes = WideInteger(Section, 32);
		if (Link == 0 || Link >= Count || WideInteger(Section, 56) != 24 || Bytes % 24 != 0)
		{
			throw std::runtime_error("Invalid ELF symbol table.");
		}
		const auto Names = ReadHeader(Stream, Offset + std::uint64_t(Link) * Stride, 64);
		if (Integer(Names, 4, 4) != 3) // SHT_STRTAB
		{
			throw std::runtime_error("Invalid ELF symbol string section.");
		}
		const auto NamesSize = WideInteger(Names, 32);
		const auto SymbolsOffset = WideInteger(Section, 24);
		const auto NamesOffset = WideInteger(Names, 24);
		RequireRange(SymbolsOffset, Bytes, Size);
		RequireRange(NamesOffset, NamesSize, Size);
		const std::string Symbols = ReadHeader(Stream, SymbolsOffset, Bytes);
		const std::string Strings = ReadHeader(Stream, NamesOffset, NamesSize);
		for (std::size_t Pos = 0; Pos < Symbols.size(); Pos += 24)
		{
			const auto Info = Integer(Symbols, Pos + 4, 1);
			// Android's linker version script localizes non-JNI functions in .symtab.
			const auto Binding = Info >> 4;
			if ((Binding != 1 && Binding != 2 && !(AllowLocal && Type == 2 && Binding == 0)) || (Info & 15) != 2 ||
			    !HasName(Strings, Integer(Symbols, Pos, 4), Name))
			{
				continue;
			}
			// A witness is a function in an allocated code section. Absolute,
			// undefined and common symbols carry no implementation in this image.
			const auto Owner = Integer(Symbols, Pos + 6, 2);
			if (Owner == 0 || Owner >= Count || Owner >= 0xff00)
			{
				continue;
			}
			const auto Code = ReadHeader(Stream, Offset + std::uint64_t(Owner) * Stride, 64);
			const auto Base = WideInteger(Code, 16);
			const auto Length = WideInteger(Code, 32);
			const auto Address = WideInteger(Symbols, Pos + 8);
			if (Integer(Code, 4, 4) == 1 && (WideInteger(Code, 8) & 6) == 6 && Address >= Base &&
			    Address - Base < Length && WideInteger(Symbols, Pos + 16) <= Length - (Address - Base))
			{
				RequireRange(WideInteger(Code, 24), Length, Size);
				return;
			}
		}
	}
	throw std::runtime_error("Missing defined ELF host binding: " + std::string(Name));
}

void ImageReader::RequireApplePlatform(std::ifstream& Stream, std::string_view Header, std::uint64_t Size, bool IOS)
{
	std::uint64_t Offset = 32;
	const auto End = Offset + Integer(Header, 20, 4);
	RequireRange(Offset, End - Offset, Size);
	bool Found = false;
	for (unsigned Index = 0; Index < Integer(Header, 16, 4); ++Index)
	{
		RequireRange(Offset, 8, End);
		const auto Command = ReadHeader(Stream, Offset, 8);
		const auto Type = Integer(Command, 0, 4);
		const auto Length = Integer(Command, 4, 4);
		if (Length < 8 || Length % 8 != 0)
		{
			throw std::runtime_error("Invalid Mach-O load command.");
		}
		RequireRange(Offset, Length, End);
		// Both Apple targets use arm64. Check all deployment commands so
		// conflicting or simulator records cannot pass via the first match.
		if (Type == 0x32) // LC_BUILD_VERSION
		{
			RequireRange(0, 24, Length);
			const auto Version = ReadHeader(Stream, Offset, 24);
			if (Integer(Version, 8, 4) != (IOS ? 2u : 1u) || Integer(Version, 20, 4) != (Length - 24) / 8)
			{
				throw std::runtime_error("Invalid Mach-O deployment platform or build tool records.");
			}
			Found = true;
		}
		else if (Type == 0x24 || Type == 0x25 || Type == 0x2f || Type == 0x30) // LC_VERSION_MIN_*
		{
			if (Type != (IOS ? 0x25u : 0x24u) || Length != 16)
			{
				throw std::runtime_error("Unexpected Mach-O minimum deployment platform.");
			}
			Found = true;
		}
		Offset += Length;
	}
	if (!Found || Offset != End)
	{
		throw std::runtime_error("Missing or malformed Mach-O deployment platform.");
	}
}

void ImageReader::RequireMachSymbol(std::ifstream& Stream, std::string_view Header, std::uint64_t Size,
                                    std::string_view Name, bool AllowLocal)
{
	const std::string Decorated = "_" + std::string(Name);
	std::uint64_t Offset = 32;
	const auto CommandsEnd = Offset + Integer(Header, 20, 4);
	RequireRange(Offset, CommandsEnd - Offset, Size);
	// n_sect numbers sections starting at one across all segments.
	// Preserve the numbering even for data and zero-fill sections.
	std::vector<std::pair<std::uint64_t, std::uint64_t>> Code(1);
	std::string Table;
	for (unsigned Index = 0; Index < Integer(Header, 16, 4); ++Index)
	{
		RequireRange(Offset, 8, CommandsEnd);
		const auto Command = ReadHeader(Stream, Offset, 8);
		const auto Length = Integer(Command, 4, 4);
		if (Length < 8)
		{
			throw std::runtime_error("Invalid Mach-O load command.");
		}
		RequireRange(Offset, Length, CommandsEnd);
		if (Integer(Command, 0, 4) == 2) // LC_SYMTAB
		{
			if (Length != 24 || !Table.empty())
			{
				throw std::runtime_error("Invalid or duplicate Mach-O symbol table.");
			}
			Table = ReadHeader(Stream, Offset, 24);
		}
		else if (Integer(Command, 0, 4) == 0x19) // LC_SEGMENT_64
		{
			RequireRange(0, 72, Length);
			const auto Segment = ReadHeader(Stream, Offset, 72);
			const auto Count = Integer(Segment, 64, 4);
			if (Count > (Length - 72) / 80 || Count > 256 - Code.size())
			{
				throw std::runtime_error("Invalid Mach-O section count.");
			}
			for (unsigned SectionIndex = 0; SectionIndex < Count; ++SectionIndex)
			{
				const auto Section = ReadHeader(Stream, Offset + 72 + SectionIndex * 80, 80);
				auto& Range = Code.emplace_back();
				if ((Integer(Segment, 60, 4) & 4) && (Integer(Section, 64, 4) & 0x80000400))
				{
					Range = {WideInteger(Section, 32), WideInteger(Section, 40)};
					RequireRange(Integer(Section, 48, 4), Range.second, Size);
				}
			}
		}
		Offset += Length;
	}
	if (!Table.empty())
	{
		const auto Bytes = std::uint64_t(Integer(Table, 12, 4)) * 16;
		const auto StringSize = Integer(Table, 20, 4);
		RequireRange(Integer(Table, 8, 4), Bytes, Size);
		RequireRange(Integer(Table, 16, 4), StringSize, Size);
		const auto Symbols = ReadHeader(Stream, Integer(Table, 8, 4), Bytes);
		const auto Strings = ReadHeader(Stream, Integer(Table, 16, 4), StringSize);
		for (std::size_t Pos = 0; Pos < Symbols.size(); Pos += 16)
		{
			// Require N_SECT and exclude debug entries. A device link may clear N_EXT.
			const auto Type = Integer(Symbols, Pos + 4, 1) & 0xef;
			const auto Section = Integer(Symbols, Pos + 5, 1);
			if ((Type == 0x0f || (AllowLocal && Type == 0x0e)) && Section < Code.size() &&
			    HasName(Strings, Integer(Symbols, Pos, 4), Decorated))
			{
				const auto [Base, Length] = Code[Section];
				const auto Address = WideInteger(Symbols, Pos + 8);
				if (Address >= Base && Address - Base < Length)
				{
					return;
				}
			}
		}
	}
	throw std::runtime_error("Missing defined Mach-O host binding: " + std::string(Name));
}
} // namespace Mod::BuildTool
