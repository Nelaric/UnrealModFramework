// Copyright (c) 2026 Nelaric Contributors
/** @file ModFontFaceFormat.cpp
 * @brief Checks font directories and serialized Slate glyph data before
 * a game can mount the containing Pak.
 */
#include "Font/ModFontFaceFormat.h"

#include "HAL/PlatformMemory.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"

namespace ModContent::FontFace
{
namespace
{
// OpenType directory fields use network byte order. Validate the file
// ranges without asking the renderer to construct a face on a worker.
uint32 BigWord(const uint8* P)
{
	return (uint32(P[0]) << 24) | (uint32(P[1]) << 16) | (uint32(P[2]) << 8) | P[3];
}

bool Directory(TConstArrayView<uint8> Bytes, uint32 Offset, int32& Budget)
{
	const uint32 Size = Bytes.Num();
	if (Size < 12 || Offset > Size - 12)
	{
		return false;
	}
	const uint8* Start = Bytes.GetData() + Offset;
	const uint32 Format = BigWord(Start);
	const int32 Count = (int32(Start[4]) << 8) | Start[5];
	if ((Format != 0x00010000 && Format != 0x4f54544f && Format != 0x74727565 && Format != 0x74797031) || !Count ||
	    Count > Budget || 16u * Count > Size - Offset - 12)
	{
		return false;
	}
	Budget -= Count;
	for (int32 I = 0; I < Count; ++I)
	{
		const uint8* Entry = Start + 12 + 16 * I;
		const uint32 Position = BigWord(Entry + 8);
		if (Position > Size || BigWord(Entry + 12) > Size - Position)
		{
			return false;
		}
	}
	return true;
}

bool FontFile(TConstArrayView<uint8> Bytes)
{
	if (Bytes.Num() < 12)
	{
		return false;
	}
	const uint8* Start = Bytes.GetData();
	const uint32 Format = BigWord(Start);
	if (Format == 0x774f4646 || Format == 0x774f4632) // WOFF or WOFF2
	{
		const int32 Header = Format == 0x774f4646 ? 44 : 48;
		return Bytes.Num() >= Header && BigWord(Start + 8) == uint32(Bytes.Num()) &&
		       BigWord(Start + 16) <= uint32(MaxSectionSize);
	}
	// A collection shares tables between faces, but each face has its own
	// directory. Bound total traversal even for repeated directory offsets.
	int32 Budget = Bytes.Num() / 16;
	if (Format != 0x74746366) // ttcf
	{
		return Directory(Bytes, 0, Budget);
	}
	const uint32 Count = BigWord(Start + 8);
	if (!Count || Count > uint32((Bytes.Num() - 12) / 4))
	{
		return false;
	}
	for (uint32 I = 0; I < Count; ++I)
	{
		if (!Directory(Bytes, BigWord(Start + 12 + 4 * I), Budget))
		{
			return false;
		}
	}
	return true;
}

bool Array(FMemoryReaderView& Ar, TConstArrayView<uint8> File, int32 Stride, TConstArrayView<uint8>& Out)
{
	int32 Count = 0;
	Ar << Count;
	if (Ar.IsError() || Count < 0 || Count > (Ar.TotalSize() - Ar.Tell()) / Stride)
	{
		return false;
	}
	Out = File.Slice(static_cast<int32>(Ar.Tell()), Count * Stride);
	Ar.Seek(Ar.Tell() + Out.Num());
	return true;
}

// A glyph describes either contour windings or a sequence of line,
// quadratic and cubic segments. Each control point is a pair of int16s.
bool Geometry(FMemoryReaderView& Ar, TConstArrayView<uint8> File)
{
	uint32 Reverse = 0;
	Ar << Reverse;
	TConstArrayView<uint8> Glyphs, Contours, Coordinates;
	constexpr int32 EntryBytes = 25;
	if (Reverse > 1 || !Array(Ar, File, EntryBytes, Glyphs) || !Array(Ar, File, 1, Contours) ||
	    !Array(Ar, File, 2, Coordinates))
	{
		return false;
	}
	int32 Remaining = Contours.Num();
	for (int32 I = 0; I < Glyphs.Num(); I += EntryBytes)
	{
		const uint8* Entry = Glyphs.GetData() + I;
		const uint8 Flags = Entry[4];
		const int32 Count = FPlatformMemory::ReadUnaligned<int32>(Entry + 5);
		const int32 Offset = FPlatformMemory::ReadUnaligned<int32>(Entry + 9);
		const int32 Length = FPlatformMemory::ReadUnaligned<int32>(Entry + 13);
		const int32 Point = FPlatformMemory::ReadUnaligned<int32>(Entry + 17);
		const int32 Values = FPlatformMemory::ReadUnaligned<int32>(Entry + 21);
		if (Count < 0 || Count > MAX_int32 - 7 || Offset < 0 || Length < 0 || Length > Remaining ||
		    Offset > Contours.Num() - Length || Point < 0 || Values < 0 || Point > Coordinates.Num() / 2 - Values)
		{
			return false;
		}
		Remaining -= Length;
		if (Flags == 4 || Flags == 20)
		{
			int32 Ends = 0;
			int64 Expected = 0;
			for (uint8 Edge : Contours.Slice(Offset, Length))
			{
				if (!(Edge & 3) || (Edge & 0x84))
				{
					return false;
				}
				Expected += 2 * (Edge & 3);
				Ends += (Edge & 8) != 0;
			}
			if (Ends != Count || Expected != Values || (Length && !(Contours[Offset + Length - 1] & 8)))
			{
				return false;
			}
		}
		else if (Values || (Flags == 2 ? Length != (Count + 7) / 8 : Flags > 1 || Count || Length))
		{
			return false;
		}
	}
	return true;
}

} // namespace

bool ValidateData(TConstArrayView<uint8> File)
{
	FMemoryReaderView Ar(MakeMemoryView(File), true);
	TConstArrayView<uint8> Font;
	if (!Array(Ar, File, 1, Font) || !FontFile(Font))
	{
		return false;
	}
	int32 Faces = 0;
	Ar << Faces;
	if (Ar.IsError() || Faces < 0 || Faces > (Ar.TotalSize() - Ar.Tell()) / 16)
	{
		return false;
	}
	for (int32 I = 0; I < Faces; ++I)
	{
		if (!Geometry(Ar, File))
		{
			return false;
		}
	}
	return Ar.Tell() == Ar.TotalSize();
}

bool ReadFile(const FResourceSlot& Slot, TConstArrayView<uint8>& OutFile)
{
	if (Slot.Version != Version || !Slot.Kind.Equals(Kind, ESearchCase::CaseSensitive) ||
	    !Slot.Dependencies.IsEmpty() || Slot.Input.Num() < 2 || Slot.Input.Num() > MaxSectionSize)
	{
		return false;
	}
	const TConstArrayView<uint8> File = MakeArrayView(Slot.Input).RightChop(1);
	const EPolicy Policy = static_cast<EPolicy>(Slot.Input[0]);
	if (!(Policy == EPolicy::LazyLoad ? ValidateData(File) : Policy == EPolicy::Stream && FontFile(File)))
	{
		return false;
	}
	OutFile = File;
	return true;
}

bool VisitFiles(const FPortableContent& Content, TFunctionRef<bool(FString, TConstArrayView<uint8>)> Visit,
                FString& Error)
{
	const FString Root = TEXT("/") + Content.PluginName + TEXT("/");
	TSet<FString> Paths;
	int64 Remaining = MaxSectionSize;
	for (const FPortablePackage& Package : Content.Packages)
	{
		for (const FPortableExport& Object : Package.Exports)
		{
			if (Object.Relocations.IsEmpty())
			{
				continue;
			}
			const FRelocation& Last = Object.Relocations.Last();
			if (Last.Kind != ERelocation::Resource || !Package.Resources.IsValidIndex(Last.Index))
			{
				continue;
			}
			const FResourceSlot& Slot = Package.Resources[Last.Index];
			if (Slot.Kind != Kind)
			{
				continue;
			}
			TConstArrayView<uint8> File;
			if (!Package.PackageName.StartsWith(Root, ESearchCase::CaseSensitive) ||
			    Object.ObjectName.Contains(TEXT("/")) || Object.ObjectName.Contains(TEXT(".")) ||
			    Slot.Input.Num() > Remaining || !ReadFile(Slot, File))
			{
				Error = TEXT("Invalid external font data or name in ") + Package.PackageName;
				return false;
			}

			// Nested faces use the folder of their owning package but their
			// own export name, just like UFontFace::GetCookedFilename.
			const FString Folder = FPaths::GetPath(Package.PackageName.Mid(Root.Len()));
			FString Path = TEXT("Content") / Folder / (Object.ObjectName + TEXT(".ufont"));
			if (!IsSafePath(Path) || Paths.Contains(Path))
			{
				Error = TEXT("Invalid or conflicting mounted font filename: ") + Path;
				return false;
			}
			Remaining -= File.Num();
			Paths.Add(Path);
			if (!Visit(MoveTemp(Path), File))
			{
				return false;
			}
		}
	}
	return true;
}
} // namespace ModContent::FontFace
