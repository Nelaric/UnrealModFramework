// Copyright (c) 2026 Nelaric Contributors
/** @file ModNiagaraExport.cpp
 * @brief Relocates a trusted, native Niagara compute shader map.
 * @details Only the installed game's frozen image is valid for its ABI.
 * Capture package names without instantiating the image on the worker.
 */
#include "ModNiagaraExport.h"

#include "ModNiagaraScriptData.h"

#include "Compression/CompressedBuffer.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Material/ModMaterialShaderMap.h"
#include "Memory/SharedBuffer.h"
#include "Misc/ByteSwap.h"
#include "Misc/SecureHash.h"
#include "Serialization/MemoryLayout.h"
#include "Shader.h"
#include "ShaderCodeLibrary.h"

namespace ModContent::NiagaraMaps
{
namespace ScriptStreams
{
constexpr int32 HashSize = 20;
constexpr int32 MaxMaps = 64;
constexpr int32 MaxEntries = 65536;

/// A view of an installed script. No object pointers are reconstructed.
struct FCursor
{
	const FScriptData& Data;
	int32 At;

	int32 Remaining() const
	{
		return Data.Bytes.Num() - At;
	}

	const uint8* Current() const
	{
		return Data.Bytes.GetData() + At;
	}

	bool Skip(int64 Count)
	{
		if (Count < 0 || Count > Remaining())
		{
			return false;
		}
		At += int32(Count);
		return true;
	}

	template <typename T> bool Read(T& Value)
	{
		if (Remaining() < int32(sizeof(Value)))
		{
			return false;
		}
		FMemory::Memcpy(&Value, Current(), sizeof(Value));
		At += int32(sizeof(Value));
		return true;
	}

	bool Word(uint32 Expected)
	{
		uint32 Value;
		return Read(Value) && Value == Expected;
	}

	bool Count(int32& Value)
	{
		return Read(Value) && Value >= 0 && Value <= MaxEntries;
	}

	bool Name(TArray<FRelocation>& Names)
	{
		const int32 Offset = At;
		int32 Index, Number;
		if (Names.Num() >= MaxEntries || !Read(Index) || !Data.Names.IsValidIndex(Index) || !Read(Number) || Number < 0)
		{
			return false;
		}
		Names.Add({Offset, ERelocation::Name, Index, Number});
		return true;
	}

	// The Niagara pointer table stores each data interface class as a
	// full FString. It is independent of the package name map.
	bool ClassString()
	{
		int32 Length;
		if (!Read(Length) || Length < -NAME_SIZE || Length > NAME_SIZE || FMath::Abs(Length) < 2)
		{
			return false;
		}
		const int32 Width = Length < 0 ? 2 : 1;
		const int32 Size = FMath::Abs(Length) * Width;
		if (Size > Remaining())
		{
			return false;
		}
		for (int32 Index = 0; Index < Size; Index += Width)
		{
			const bool bTerminator = Current()[Index] == 0 && (Width == 1 || Current()[Index + 1] == 0);
			if (bTerminator != (Index == Size - Width))
			{
				return false;
			}
		}
		return Skip(Size);
	}
};

/// Offsets of package names are retained only for the chosen map.
struct FMapSpan
{
	int32 First = 0;
	int32 End = 0;
	FName Platform;
	bool bShared = false;
	FSHAHash CodeHash;
	TArray<FRelocation> Names;
};

bool ReadPatches(FCursor& Reader, int32 Groups, uint32 FrozenSize, bool bVTable, TArray<FRelocation>& Names)
{
	for (int32 Group = 0; Group < Groups; ++Group)
	{
		int32 Count;
		if (!(bVTable ? Reader.Skip(8) : Reader.Name(Names)) || !Reader.Count(Count) || !Count ||
		    Count > Reader.Remaining() / (bVTable ? 8 : 4))
		{
			return false;
		}
		for (int32 Patch = 0; Patch < Count; ++Patch)
		{
			uint32 Offset;
			if ((bVTable && !Reader.Skip(4)) || !Reader.Read(Offset) || Offset > FrozenSize - 8)
			{
				return false;
			}
		}
	}
	return true;
}

// FMemoryImageResult serializes layout dependencies first. Shader and
// vertex factory types are 64-bit hashed names. Only the dependencies,
// name patch groups and final platform use package-local FName indices.
bool ReadImage(FCursor& Reader, TArray<FRelocation>& Names)
{
	FPlatformTypeLayoutParameters Layout;
	Layout.InitializeForCurrent();
	uint32 Size;
	int32 Dependencies;
	if (Layout.Is32Bit() || Layout.WithEditorOnly() || !Reader.Word(Layout.MaxFieldAlignment) ||
	    !Reader.Word(Layout.Flags) || !Reader.Read(Size) || Size < 8 || !Reader.Skip(Size) ||
	    !Reader.Count(Dependencies) || Dependencies > Reader.Remaining() / 32)
	{
		return false;
	}
	for (int32 Index = 0; Index < Dependencies; ++Index)
	{
		if (!Reader.Name(Names) || !Reader.Skip(24))
		{
			return false;
		}
	}
	int32 Types, Factories, Interfaces;
	if (!Reader.Count(Types) || !Reader.Count(Factories) || !Reader.Skip(8 * (Types + Factories)) ||
	    !Reader.Count(Interfaces))
	{
		return false;
	}
	for (int32 Index = 0; Index < Interfaces; ++Index)
	{
		if (!Reader.ClassString())
		{
			return false;
		}
	}
	int32 VTables, ScriptNames, ImageNames;
	return Reader.Count(VTables) && Reader.Count(ScriptNames) && Reader.Count(ImageNames) &&
	       ReadPatches(Reader, VTables, Size, true, Names) && ReadPatches(Reader, ScriptNames, Size, false, Names) &&
	       ReadPatches(Reader, ImageNames, Size, false, Names);
}

// The symbols buffer has no external length. Its network-order header
// includes the entire compressed size. Check it before passing a bounded
// view to the engine for header and checksum validation.
bool ReadSymbols(FCursor& Reader)
{
	constexpr int32 HeaderSize = 64;
	const uint8* Start = Reader.Current();
	uint64 WireSize;
	if (Reader.Remaining() < HeaderSize || !Reader.Skip(24) || !Reader.Read(WireSize))
	{
		return false;
	}
	const uint64 Size = NETWORK_ORDER64(WireSize);
	if (Size < HeaderSize || Size - 32 > uint64(Reader.Remaining()) || !Reader.Skip(int64(Size) - 32))
	{
		return false;
	}
	const auto Symbols = FCompressedBuffer::FromCompressed(FSharedBuffer::MakeView(Start, Size));
	return !Symbols.IsNull() && Symbols.GetCompressedSize() == Size;
}

bool ReadInlineCode(FCursor& Reader, const FSHAHash& Expected)
{
	int32 Count;
	if (!Reader.Count(Count) || !Count || Count > Reader.Remaining() / HashSize)
	{
		return false;
	}
	FSHAHash Hash;
	FSHA1::HashBuffer(Reader.Current(), Count * HashSize, Hash.Hash);
	if (Hash != Expected || !Reader.Skip(Count * HashSize) || !Reader.Word(uint32(Count)))
	{
		return false;
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		// A shader resource has two length-prefixed shared buffers
		// (a 12-byte header and code), then the compressed symbols.
		uint64 HeaderBytes, CodeBytes;
		int32 FullSize, CodeSize;
		if (!Reader.Read(HeaderBytes) || HeaderBytes != 12 || !Reader.Read(FullSize) || !Reader.Read(CodeSize) ||
		    CodeSize <= 0 || FullSize < CodeSize || !Reader.Word(uint32(SF_Compute)) || !Reader.Read(CodeBytes) ||
		    !CodeBytes || CodeBytes > uint64(FullSize) || !Reader.Skip(int64(CodeBytes)) || !ReadSymbols(Reader))
		{
			return false;
		}
	}
	return true;
}

bool ReadMap(FCursor& Reader, TConstArrayView<uint8> BaseHash, FMapSpan& Span)
{
	Span.First = Reader.At;
	int32 Permutations;
	uint32 Shared;
	if (!Reader.Word(1) || !Reader.Count(Permutations) || !Permutations || !Reader.Word(HashSize) ||
	    Reader.Remaining() < HashSize || FMemory::Memcmp(Reader.Current(), BaseHash.GetData(), HashSize) != 0 ||
	    !Reader.Skip(HashSize) || !Reader.Word(1) || !ReadImage(Reader, Span.Names) || !Reader.Read(Shared) ||
	    Shared > 1 || !Reader.Name(Span.Names) || !Reader.Read(Span.CodeHash.Hash) || Span.CodeHash == FSHAHash())
	{
		return false;
	}
	const FRelocation& Platform = Span.Names.Last();
	Span.Platform = FName(Reader.Data.Names[Platform.Index], Platform.Number);
	Span.bShared = Shared != 0;
	if (Span.Platform.IsNone() || (!Span.bShared && !ReadInlineCode(Reader, Span.CodeHash)))
	{
		return false;
	}
	Span.End = Reader.At;
	return true;
}

bool ReadTable(FCursor& Reader, int32 Count, TConstArrayView<uint8> BaseHash, FName Platform,
               TFunctionRef<bool()> IsCancelled, FMapSpan& Selected)
{
	TSet<FName> Seen;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FMapSpan Span;
		if (IsCancelled() || !ReadMap(Reader, BaseHash, Span) || Seen.Contains(Span.Platform))
		{
			return false;
		}
		Seen.Add(Span.Platform);
		if (Span.Platform == Platform)
		{
			Selected = MoveTemp(Span);
		}
	}
	return !Reader.Remaining() && Selected.End != 0;
}

bool FindTable(const FScriptData& Data, TConstArrayView<uint8> BaseHash, FName Platform,
               TFunctionRef<bool()> IsCancelled, FMapSpan& Selected)
{
	// The tagged or unversioned property prefix has no universal byte
	// length. Require a unique suffix with exact counts, script hash,
	// native layout and an exact end at the script's export boundary.
	int64 Work = int64(Data.Bytes.Num()) * 4;
	const int32 Last = Data.Bytes.Num() - 16 - HashSize;
	for (int32 Offset = 0; Offset <= Last; ++Offset)
	{
		if (((Offset & 0xffff) == 0 && IsCancelled()) || Work < 0)
		{
			return false;
		}
		const uint8* Start = Data.Bytes.GetData() + Offset;
		if (!Start[0] || Start[0] > MaxMaps || Start[1] || Start[2] || Start[3] || Start[4] != 1 ||
		    Start[12] != HashSize || FMemory::Memcmp(Start + 16, BaseHash.GetData(), HashSize) != 0)
		{
			continue;
		}
		FCursor Reader{Data, Offset + 4};
		FMapSpan Candidate;
		if (ReadTable(Reader, Start[0], BaseHash, Platform, IsCancelled, Candidate))
		{
			if (Selected.End)
			{
				return false;
			}
			Selected = MoveTemp(Candidate);
		}
		Work -= Reader.At - Offset;
	}
	return Selected.End != 0 && Work >= 0 && !IsCancelled();
}

bool Emit(const FScriptData& Data, const FMapSpan& Span, FResourceArtifact& Out)
{
	if (Span.bShared)
	{
		// Resolve only the active platform after the entire table was
		// parsed. A detached shader library cannot satisfy this request.
		auto Resource = FShaderCodeLibrary::LoadResource(Span.CodeHash, nullptr);
		if (!Resource || FDataDrivenShaderPlatformInfo::GetName(Resource->GetPlatform()) != Span.Platform ||
		    MaterialMaps::OrderedCodeHash(*Resource) != Span.CodeHash)
		{
			return false;
		}
	}
	FResourceArtifact Result;
	constexpr int32 Count = 1;
	Result.Bytes.AddUninitialized(sizeof(Count));
	FMemory::Memcpy(Result.Bytes.GetData(), &Count, sizeof(Count));
	Result.Bytes.Append(Data.Bytes.GetData() + Span.First, Span.End - Span.First);
	TMap<int32, int32> Local;
	for (FRelocation Name : Span.Names)
	{
		const int32 Original = Name.Index;
		int32& Index = Local.FindOrAdd(Original, INDEX_NONE);
		if (Index == INDEX_NONE)
		{
			Index = Result.Names.Add(Data.Names[Original].GetPlainNameString());
		}
		Name.Index = Index;
		Name.Offset = Name.Offset - Span.First + int32(sizeof(Count));
		FMemory::Memzero(Result.Bytes.GetData() + Name.Offset, 8);
		Result.Relocations.Add(Name);
	}
	Out = MoveTemp(Result);
	return true;
}
} // namespace ScriptStreams

bool SelectCookedShaderMaps(FName PackageName, FName AssetName, const FString& Script, TConstArrayView<uint8> BaseHash,
                            FName Platform, TFunctionRef<bool()> IsCancelled, FResourceArtifact& Out, FString& Error)
{
	using namespace ScriptStreams;
	if (Platform.IsNone() || BaseHash.Num() != HashSize || FMemory::MemIsZero(BaseHash.GetData(), HashSize))
	{
		Error = TEXT("Missing host Niagara shader platform or script compile hash.");
		return false;
	}
	FScriptData Data;
	if (!ReadScriptData(PackageName, AssetName, Script, IsCancelled, Data, Error))
	{
		return false;
	}
	FMapSpan Selected;
	if (!FindTable(Data, BaseHash, Platform, IsCancelled, Selected))
	{
		Error = TEXT("No unique native Niagara shader map for ") + Platform.ToString() + TEXT(" in ") +
		        PackageName.ToString() + TEXT(":") + Script;
		return false;
	}
	if (!Emit(Data, Selected, Out))
	{
		Error = TEXT("Missing or incompatible Niagara shader library resource in ") + PackageName.ToString();
		return false;
	}
	return true;
}
} // namespace ModContent::NiagaraMaps
