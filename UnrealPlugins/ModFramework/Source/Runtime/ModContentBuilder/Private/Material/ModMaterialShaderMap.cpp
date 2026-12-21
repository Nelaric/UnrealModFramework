// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialShaderMap.cpp
 * @brief Selects native shader resources from a loaded host template.
 * @details Cooked games omit type dependency tracking. Re-freezing
 * derived FShader objects is unsafe. The original on-disk memory image
 * already contains the required relocations for the target.
 */
#include "ModMaterialShaderMap.h"

#include "ModMaterialExport.h"

#include "Compression/CompressedBuffer.h"
#include "Memory/CompositeBuffer.h"
#include "Serialization/MemoryWriter.h"
#include "ShaderCodeLibrary.h"
#include "ShaderCore.h"
#include "UObject/NameTypes.h"

namespace ModContent::MaterialMaps
{
namespace
{
constexpr int32 MaxShaderCount = 1024 * 1024;
constexpr int32 MaxLocations = 1024;

// Nothing from the cooked disk image is materialized as a C++ pointer.
// Only read fixed-width values and offsets within the current span.
struct FCursor
{
	TConstArrayView<uint8> Bytes;
	int32 At = 0;

	int32 Remaining() const
	{
		return Bytes.Num() - At;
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
		if (Remaining() < int32(sizeof(T)))
		{
			return false;
		}
		FMemory::Memcpy(&Value, Bytes.GetData() + At, sizeof(T));
		At += int32(sizeof(T));
		return true;
	}

	bool Word(uint32 Expected)
	{
		uint32 Value;
		return Read(Value) && Value == Expected;
	}

	bool Hash(const FSHAHash& Expected)
	{
		return Skip(sizeof(Expected.Hash)) &&
		       FMemory::Memcmp(Bytes.GetData() + At - sizeof(Expected.Hash), Expected.Hash, sizeof(Expected.Hash)) == 0;
	}

	bool Name(int32 NameCount)
	{
		int32 Index, Number;
		return Read(Index) && Index >= 0 && Index < NameCount && Read(Number) && Number >= 0;
	}
};

struct FMaterialBlock
{
	int32 NameStart = 0;
	int32 NameEnd = 0;
	int32 NameCount = 0;
	int32 PlatformIndex = INDEX_NONE;
	TStaticArray<int32, FSurfaceNamePatch::RoleCount> Inputs{InPlace, INDEX_NONE};
	int32 BodyStart = 0;
	int32 BodySize = 0;
	TArray<FMaterialResourceLocOnDisk> Locations;
};

// FNameEntrySerialized stores an ANSI or UTF-16 FString followed by two
// historical uint16 hashes. Avoid interning names during candidate scans.
bool ReadName(FCursor& Reader, FStringView Platform, bool& bPlatform)
{
	int32 Length;
	if (!Reader.Read(Length) || Length == 0 || Length < -NAME_SIZE || Length > NAME_SIZE)
	{
		return false;
	}
	const int32 Size = FMath::Abs(Length);
	const bool bWide = Length < 0;
	const int32 Width = bWide ? 2 : 1;
	bPlatform = Size == Platform.Len() + 1;
	if (Reader.Remaining() < Size * Width + 4)
	{
		return false;
	}
	for (int32 Index = 0; Index < Size; ++Index)
	{
		const uint8* Unit = Reader.Bytes.GetData() + Reader.At;
		const uint16 Value = bWide ? uint16(Unit[0] | (uint16(Unit[1]) << 8)) : uint16(Unit[0]);
		if ((Value == 0) != (Index == Size - 1))
		{
			return false;
		}
		if (bPlatform && Index < Size - 1 && FChar::ToLower(TCHAR(Value)) != FChar::ToLower(Platform[Index]))
		{
			bPlatform = false;
		}
		Reader.At += Width;
	}
	return Reader.Skip(4);
}

// Resolve template spellings only after locating a unique native block.
// Avoid interning strings from the export during discovery.
void FindInputNames(TConstArrayView<uint8> Bytes, FMaterialBlock& Block, SurfaceIR::EKind Kind)
{
	const FStringView Expected[] = {TEXT("Color"),       TEXT("Roughness"), FSurfaceNamePatch::SampleName(Kind),
	                                TEXT("UMF_Normal"),  TEXT("UMF_Masks"), TEXT("UMF_Coverage"),
	                                TEXT("UMF_Emission")};
	static_assert(UE_ARRAY_COUNT(Expected) == FSurfaceNamePatch::RoleCount);
	FCursor Reader{Bytes, Block.NameStart + int32(sizeof(int32))};
	for (int32 Index = 0; Index < Block.NameCount; ++Index)
	{
		const int32 Start = Reader.At;
		for (int32 Role = 0; Role < FSurfaceNamePatch::RoleCount; ++Role)
		{
			Reader.At = Start;
			bool bMatches;
			if (!ReadName(Reader, Expected[Role], bMatches))
			{
				return;
			}
			if (bMatches)
			{
				// Ambiguous spellings cannot select a unique input.
				int32& Found = Block.Inputs[Role];
				Found = Found == INDEX_NONE ? Index : INDEX_NONE - 1;
				break;
			}
		}
	}
}

bool ReadBlock(FCursor Reader, const FString& Platform, FMaterialBlock& Block, int64& Work)
{
	int32 Count;
	if (!Reader.Read(Count) || Count <= 0 || Count > MaxLocations)
	{
		return false;
	}
	Block.NameStart = Reader.At;
	if (!Reader.Read(Block.NameCount) || Block.NameCount <= 0 || Block.NameCount > MaxShaderNames ||
	    Block.NameCount > Reader.Remaining() / 9)
	{
		return false;
	}
	for (int32 Index = 0; Index < Block.NameCount; ++Index)
	{
		const int32 Begin = Reader.At;
		bool bPlatform = false;
		const bool bValid = ReadName(Reader, Platform, bPlatform);
		Work -= Reader.At - Begin;
		if (!bValid || Work < 0)
		{
			return false;
		}
		if (bPlatform)
		{
			if (Block.PlatformIndex != INDEX_NONE)
			{
				return false;
			}
			Block.PlatformIndex = Index;
		}
	}
	Block.NameEnd = Reader.At;
	if (Block.PlatformIndex == INDEX_NONE || !Reader.Word(Count))
	{
		return false;
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FMaterialResourceLocOnDisk Location;
		if (!Reader.Read(Location.Offset) || !Reader.Read(Location.FeatureLevel) ||
		    !Reader.Read(Location.QualityLevel) || Location.FeatureLevel >= ERHIFeatureLevel::Num ||
		    Location.QualityLevel > EMaterialQualityLevel::Num ||
		    (Index == 0 ? Location.Offset != 0 : Location.Offset <= Block.Locations.Last().Offset))
		{
			return false;
		}
		Block.Locations.Add(Location);
	}
	if (!Reader.Read(Block.BodySize) || Block.BodySize <= 0 || Block.BodySize != Reader.Remaining() ||
	    Block.Locations.Last().Offset >= uint32(Block.BodySize))
	{
		return false;
	}
	Block.BodyStart = Reader.At;
	return true;
}

bool FindBlock(TConstArrayView<uint8> Bytes, const FString& Platform, TFunctionRef<bool()> IsCancelled,
               FMaterialBlock& Block)
{
	// The reflected prefix may use tagged or unversioned properties.
	// Locate the unique suffix by its two counts, complete name pool,
	// sorted location table and exact terminal size, never a text marker.
	int64 Work = int64(Bytes.Num()) * 4;
	const int32 Last = FMath::Min(Bytes.Num() - 24, 16 * 1024 * 1024);
	for (int32 Offset = 0; Offset <= Last; ++Offset)
	{
		if (((Offset & 0xffff) == 0 && IsCancelled()) || Work < 0)
		{
			return false;
		}
		if (Bytes[Offset + 2] || Bytes[Offset + 3] || Bytes[Offset + 7])
		{
			continue;
		}
		FMaterialBlock Candidate;
		if (ReadBlock({Bytes, Offset}, Platform, Candidate, Work))
		{
			if (Block.BodySize)
			{
				return false;
			}
			Block = MoveTemp(Candidate);
		}
	}
	return Block.BodySize != 0 && Work >= 0;
}

enum class EImagePatch
{
	VTable,
	Script,
	Frozen
};

void BindInputPatch(FSurfaceLayout& Surface, const FMaterialBlock& Block, EImagePatch Kind, int32 At, int32 Width,
                    int32 NameIndex, int32 Number, int32 Group, int32 Member, int32 Count)
{
	for (int32 Role = 0; Role < FSurfaceNamePatch::RoleCount; ++Role)
	{
		FSurfaceNamePatch& Input = Surface.Names[Role];
		if (Input.Field == INDEX_NONE || At >= Input.Field + int32(sizeof(FScriptName)) || At + Width <= Input.Field)
		{
			continue;
		}
		if (Kind != EImagePatch::Script || At != Input.Field || Input.Group != INDEX_NONE ||
		    NameIndex != Block.Inputs[Role] || Number != 0)
		{
			// Keep exact imports and default specialization independent
			// of whether this platform permits renaming the field.
			Surface.bCanRename = false;
			return;
		}
		const int32 End = Surface.ImageOffset + Surface.ImageSize;
		Input.Group = Group - End;
		Input.Member = Member - End;
		Input.NameIndex = NameIndex;
		Input.Count = Count;
	}
}

// A relocated numeric table must receive the same script tokens
// as its original copy. Preserve the internal number independently
// of the display name table. Unknown overlaps disable expansion only.
void BindNumericPatch(FPreshaderLayout& Layout, EImagePatch Kind, int32 At, int32 Width, int32 NameIndex, int32 Number)
{
	if (Layout.NumericHeader == INDEX_NONE)
	{
		return;
	}
	constexpr int32 Stride = sizeof(FMaterialNumericParameterInfo);
	constexpr int32 ArrayBytes = sizeof(TMemoryImageArray<FMaterialNumericParameterInfo>);
	if (At < Layout.NumericHeader + ArrayBytes && At + Width > Layout.NumericHeader)
	{
		Layout.NumericHeader = INDEX_NONE;
		return;
	}
	const int32 Relative = At - Layout.NumericStart;
	if (Relative >= Layout.Parameters * Stride || Relative + Width <= 0)
	{
		return;
	}
	const int32 Index = Relative / Stride;
	if (Kind != EImagePatch::Script || Relative < 0 || Relative % Stride != Layout.NameField ||
	    !Layout.InputNames.IsValidIndex(Index) || Layout.InputNames[Index].Index != INDEX_NONE)
	{
		Layout.NumericHeader = INDEX_NONE;
		return;
	}
	Layout.InputNames[Index] = {NameIndex, Number};
}

bool ReadPatches(FCursor& Reader, uint32 Groups, uint32 FrozenSize, const FMaterialBlock& Block, EImagePatch Kind,
                 int32 PatchSize, FSurfaceLayout& Surface)
{
	if (Groups > uint32(Reader.Remaining() / 12))
	{
		return false;
	}
	for (uint32 Index = 0; Index < Groups; ++Index)
	{
		const int32 Group = Reader.At;
		int32 NameIndex = INDEX_NONE, Number = 0;
		if (Kind == EImagePatch::VTable)
		{
			if (!Reader.Skip(8))
			{
				return false;
			}
		}
		else if (!Reader.Read(NameIndex) || NameIndex < 0 || NameIndex >= Block.NameCount || !Reader.Read(Number) ||
		         Number < 0)
		{
			return false;
		}
		if (Surface.ImageSize && Kind != EImagePatch::VTable)
		{
			Surface.NameOffsets.Add(Group - (Surface.ImageOffset + Surface.ImageSize));
		}
		uint32 Count;
		if (!Reader.Read(Count) || Count == 0 || Count > uint32(Reader.Remaining() / 4))
		{
			return false;
		}
		for (uint32 Patch = 0; Patch < Count; ++Patch)
		{
			uint32 Offset;
			if ((Kind == EImagePatch::VTable && !Reader.Skip(4)) || !Reader.Read(Offset) || Offset > FrozenSize - 8)
			{
				return false;
			}
			if (Surface.ImageSize &&
			    (PatchSize > Surface.ImageSize - int32(Offset) || Surface.Overlaps(int32(Offset), PatchSize)))
			{
				// No relocation may alias a protected binding. An exact
				// import can still use the original unmodified stream.
				Surface = {};
			}
			if (Surface.ImageSize && Surface.Preshaders.Overlaps(int32(Offset), PatchSize))
			{
				// Preserve the ordinary host map. This variant cannot
				// safely receive a replacement preshader array.
				Surface.Preshaders = {};
			}
			BindNumericPatch(Surface.Preshaders, Kind, int32(Offset), PatchSize, NameIndex, Number);
			if (Surface.ImageSize && Surface.bCanRename)
			{
				BindInputPatch(Surface, Block, Kind, int32(Offset), PatchSize, NameIndex, Number, Group,
				               Reader.At - int32(sizeof(Offset)), int32(Count));
			}
		}
	}
	return true;
}

// UE 5.6 serializes two copies of the target layout, one in the map
// identity and one before its frozen object. Walk the pointer tables and
// patches by their wire sizes. None of these records can be reconstructed
// by using a live object's vtable or pointer values.
bool ReadImage(FCursor& Reader, const FMaterialShaderMap& Map, const FMaterialBlock& Block, FSurfaceLayout& Surface)
{
	const auto& Id = Map.GetShaderMapId();
	const auto& Layout = Id.LayoutParams;
	uint8 Quality;
	uint32 Size;
	if (!Reader.Word(1) || !Reader.Word(1))
	{
		return false;
	}
	const int32 QualityOffset = Reader.At;
	if (!Reader.Read(Quality) || Quality != Id.QualityLevel || !Reader.Word(uint32(Id.FeatureLevel)))
	{
		return false;
	}
	const int32 IdentityOffset = Reader.At;
	if (!Reader.Hash(Id.CookedShaderMapIdHash) || !Reader.Word(Layout.MaxFieldAlignment) ||
	    !Reader.Word(Layout.Flags) || !Reader.Word(Layout.MaxFieldAlignment) || !Reader.Word(Layout.Flags) ||
	    !Reader.Read(Size) || Size < 8 || Size != Map.GetFrozenContentSize() || !Reader.Skip(Size))
	{
		return false;
	}
	if (Surface.ImageSize)
	{
		Surface.NameOffsets.Reset();
		Surface.QualityOffset = QualityOffset;
		Surface.IdentityOffset = IdentityOffset;
		Surface.ImageOffset = Reader.At - int32(Size);
		if (uint32(Surface.ImageSize) != Size || !Surface.Matches(Reader.Bytes))
		{
			Surface = {};
		}
	}
	int32 Dependencies;
	if (!Reader.Read(Dependencies) || Dependencies < 0 || Dependencies > Reader.Remaining() / 32)
	{
		return false;
	}
	for (int32 Index = 0; Index < Dependencies; ++Index)
	{
		if (Surface.ImageSize)
		{
			Surface.NameOffsets.Add(Reader.At - (Surface.ImageOffset + Surface.ImageSize));
		}
		if (!Reader.Name(Block.NameCount) || !Reader.Skip(24))
		{
			return false;
		}
	}
	int32 Types, Factories;
	uint32 VTables, ScriptNames, FrozenNames;
	if (!Reader.Read(Types) || !Reader.Read(Factories) || Types < 0 || Factories < 0 ||
	    !Reader.Skip((int64(Types) + Factories) * 8) || !Reader.Read(VTables))
	{
		return false;
	}
	const int32 ScriptCountPosition = Reader.At;
	if (!Reader.Read(ScriptNames) || !Reader.Read(FrozenNames) ||
	    !ReadPatches(Reader, VTables, Size, Block, EImagePatch::VTable, sizeof(void*), Surface) ||
	    !ReadPatches(Reader, ScriptNames, Size, Block, EImagePatch::Script, sizeof(FScriptName), Surface))
	{
		return false;
	}
	const int32 ScriptEnd = Reader.At;
	if (!ReadPatches(Reader, FrozenNames, Size, Block, EImagePatch::Frozen, sizeof(FMemoryImageName), Surface))
	{
		return false;
	}
	if (Surface.ImageSize)
	{
		Surface.ScriptCountOffset = ScriptCountPosition - (Surface.ImageOffset + Surface.ImageSize);
		Surface.ScriptEndOffset = ScriptEnd - (Surface.ImageOffset + Surface.ImageSize);
		Surface.ScriptCount = int32(ScriptNames);
		// MatchCode verifies the platform name immediately after bShared.
		Surface.NameOffsets.Add(Reader.At + int32(sizeof(int32)) - (Surface.ImageOffset + Surface.ImageSize));
	}
	return true;
}

/// Compares the inline archive directly with retained native resources.
class FCodeMatcher final : public FArchive
{
public:
	explicit FCodeMatcher(TConstArrayView<uint8> InBytes) : Bytes(InBytes)
	{
		SetIsSaving(true);
		SetIsPersistent(true);
	}

	void Serialize(void* Data, int64 Size) override
	{
		if (IsError() || Size < 0 || Size > Bytes.Num() - Position ||
		    (Size && FMemory::Memcmp(Bytes.GetData() + Position, Data, Size) != 0))
		{
			SetError();
			return;
		}
		Position += int32(Size);
	}

	int64 Tell() override
	{
		return Position;
	}

	bool Matches() const
	{
		return !IsError() && Position == Bytes.Num();
	}

private:
	TConstArrayView<uint8> Bytes;
	int32 Position = 0;
};

bool MatchCode(FCursor& Reader, const FVariant& Variant, int32 PlatformIndex, FName Platform)
{
	const bool bShared = !Variant.InlineCode;
	if (!Reader.Word(bShared ? 1 : 0) || !Reader.Word(PlatformIndex) || !Reader.Word(Platform.GetNumber()) ||
	    !Reader.Hash(Variant.CodeHash))
	{
		return false;
	}
	if (bShared)
	{
		// The library can disappear while the worker is waiting for I/O.
		auto Resolved = FShaderCodeLibrary::LoadResource(Variant.CodeHash, nullptr);
		return !Reader.Remaining() && Resolved && Resolved->GetPlatform() == Variant.Map->GetShaderPlatform() &&
		       OrderedCodeHash(*Resolved) == Variant.CodeHash;
	}

	const auto& Code = *Variant.InlineCode;
	int32 Count = Code.ShaderHashes.Num();
	if (Count <= 0 || Count > MaxShaderCount || Code.ShaderCodeResources.Num() != Count ||
	    Code.ResourceHash != Variant.CodeHash || !Reader.Word(Count))
	{
		return false;
	}
	for (const FSHAHash& Hash : Code.ShaderHashes)
	{
		if (!Reader.Hash(Hash))
		{
			return false;
		}
	}
	if (!Reader.Word(Count))
	{
		return false;
	}
	FCodeMatcher Writer(Reader.Bytes.Slice(Reader.At, Reader.Remaining()));
	for (const auto& Entry : Code.ShaderCodeResources)
	{
		const FCompositeBuffer Buffers = Entry.GetCacheBuffer();
		const auto Segments = Buffers.GetSegments();
		if (Segments.Num() != 2 || !Segments[0].GetSize() || !Segments[1].GetSize())
		{
			return false;
		}
		FSharedBuffer Header = Segments[0];
		FSharedBuffer Shader = Segments[1];
		FCompressedBuffer Symbols = Entry.GetSymbolsBuffer();
		Writer << Header << Shader << Symbols;
		if (Writer.IsError())
		{
			return false;
		}
	}
	return Writer.Matches();
}

bool SelectVariants(FProgram& Program, const FMaterialBlock& Block, FName Platform, TConstArrayView<uint8> Export,
                    TArray<uint8>& Out)
{
	TArray<FMaterialResourceLocOnDisk> Selected;
	TArray<TConstArrayView<uint8>> Streams;
	int32 ByteCount = 0;
	for (FVariant& Variant : Program.Variants)
	{
		FSurfaceLayout SelectedLayout;
		const FMaterialShaderMapId& Id = Variant.Map->GetShaderMapId();
		TConstArrayView<uint8> Match;
		for (int32 Index = 0; Index < Block.Locations.Num(); ++Index)
		{
			const auto& Loc = Block.Locations[Index];
			if (Loc.FeatureLevel != Id.FeatureLevel || Loc.QualityLevel != Id.QualityLevel)
			{
				continue;
			}
			const uint32 End =
			    Block.Locations.IsValidIndex(Index + 1) ? Block.Locations[Index + 1].Offset : uint32(Block.BodySize);
			const TConstArrayView<uint8> Span =
			    Export.Slice(Block.BodyStart + int32(Loc.Offset), int32(End - Loc.Offset));
			FCursor Reader{Span};
			FSurfaceLayout Candidate = Variant.Surface;
			if (ReadImage(Reader, *Variant.Map, Block, Candidate) &&
			    MatchCode(Reader, Variant, Block.PlatformIndex, Platform))
			{
				if (!Match.IsEmpty())
				{
					return false;
				}
				Match = Span;
				SelectedLayout = Candidate;
			}
		}
		if (Match.IsEmpty() || Match.Num() > Block.BodySize - ByteCount)
		{
			return false;
		}
		Selected.Add(FMaterialResourceLocOnDisk{uint32(ByteCount), uint8(Id.FeatureLevel), uint8(Id.QualityLevel)});
		Variant.Surface = SelectedLayout;
		Streams.Add(Match);
		ByteCount += Match.Num();
	}
	if (Selected.IsEmpty())
	{
		return false;
	}
	// Keep native names and image patches byte-for-byte. Only indices
	// into the outer location table change when other RHIs are dropped.
	FMemoryWriter Writer(Out, true);
	int32 Count = Selected.Num();
	Writer << Count;
	Writer.Serialize(const_cast<uint8*>(Export.GetData()) + Block.NameStart, Block.NameEnd - Block.NameStart);
	Program.NameCount = Block.NameCount;
	Program.NameEnd = int32(Writer.Tell());
	Writer << Selected << ByteCount;
	for (int32 Index = 0; Index < Streams.Num(); ++Index)
	{
		const auto& Stream = Streams[Index];
		FSurfaceLayout& Layout = Program.Variants[Index].Surface;
		if (Layout.ImageSize)
		{
			// Rebase only after the actual native location table has
			// been emitted. Offsets in the original export are obsolete.
			if (Writer.Tell() < 0 || Writer.Tell() > MAX_int32 - Stream.Num())
			{
				return false;
			}
			Layout.Start = int32(Writer.Tell());
			Layout.Length = Stream.Num();
			Layout.QualityOffset += Layout.Start;
			Layout.IdentityOffset += Layout.Start;
			Layout.ImageOffset += Layout.Start;
		}
		Writer.Serialize(const_cast<uint8*>(Stream.GetData()), Stream.Num());
	}
	if (Program.bBaseMaterial)
	{
		// The authoritative flag comes from this cook, not a later CVar.
		Writer.Serialize(const_cast<uint8*>(Export.GetData()) + Export.Num() - 4, 4);
	}
	return !Writer.IsError() && Out.Num() <= Export.Num();
}
} // namespace

FSHAHash OrderedCodeHash(FShaderMapResource& Resource)
{
	if (Resource.GetNumShaders() <= 0 || Resource.GetNumShaders() > MaxShaderCount)
	{
		return {};
	}
	FSHA1 Hasher;
	for (int32 Index = 0; Index < Resource.GetNumShaders(); ++Index)
	{
		FSHAHash Hash = Resource.GetShaderHash(Index);
		Hasher.Update(Hash.Hash, sizeof(Hash.Hash));
	}
	FSHAHash Digest;
	Hasher.Final();
	Hasher.GetHash(Digest.Hash);
	return Digest;
}

bool SelectCookedShaderMaps(FProgram& Program, FName Platform, TFunctionRef<bool()> IsCancelled, FString& Error)
{
	TArray<uint8> Bytes;
	if (!ReadCookedExport(Program, IsCancelled, Bytes, Error))
	{
		return false;
	}
	int32 End = Bytes.Num();
	if (Program.bBaseMaterial)
	{
		uint32 ForceNanite;
		End -= 4;
		if (End < 0 || !FCursor{Bytes, End}.Read(ForceNanite) || ForceNanite > 1)
		{
			Error = TEXT("Invalid cooked material Nanite usage flag.");
			return false;
		}
	}
	FMaterialBlock Block;
	if (!FindBlock(MakeArrayView(Bytes.GetData(), End), Platform.GetPlainNameString(), IsCancelled, Block))
	{
		Error = TEXT("No unique native shader resource table in ") + Program.PackageName.ToString();
		return false;
	}
	// All permutations in this block belong to one authenticated template.
	if (const FVariant* Host =
	        Program.Variants.FindByPredicate([](const FVariant& Item) { return Item.Surface.ImageSize != 0; }))
	{
		FindInputNames(Bytes, Block, Host->Surface.Kind);
	}
	TArray<uint8> Selected;
	if (IsCancelled() || !SelectVariants(Program, Block, Platform, Bytes, Selected))
	{
		Error = TEXT("Host shader map layout, code or target identity differs in ") + Program.PackageName.ToString();
		return false;
	}
	Program.Stream = MoveTemp(Selected);
	return true;
}
} // namespace ModContent::MaterialMaps
