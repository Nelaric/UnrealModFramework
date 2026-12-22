// Copyright (c) 2026 Nelaric Contributors
/** @file ModPropertyReader.cpp
 * @brief Interprets UE 5.6 tagged properties without interning names.
 * @details Tag lengths count the expanded data. The input cursor counts
 * portable bytes and accepts a resource only at a compatible value.
 */
#include "ModPropertyValidator.h"

#include "Algo/BinarySearch.h"
#include "Material/ModSurfaceProgram.h"
#include "Material/ModTextureSurfaces.h"
#include "ModPerPlatformProperty.h"
#include "ModRigValidation.h"
#include "Texture/ModTextureFormat.h"
#include "SkeletalMesh/ModSkeletalMeshFormat.h"
#include "UObject/ObjectMacros.h"

namespace ModContent
{
namespace PropertyValidation
{
constexpr int32 MaxDepth = 32;
constexpr int32 MaxFields = 65535;
constexpr int32 MaxTypeNodes = 64;
constexpr int32 MaxElements = 1024 * 1024;
constexpr int32 MaxStringUnits = 16 * 1024 * 1024;

/// UE 5.6 binary tag options, independent of the address of FProperty.
enum ETagFlags : uint8
{
	HasIndex = 1,
	HasGuid = 2,
	HasExtensions = 4,
	Native = 8,
	TrueValue = 16,
	Skipped = 32
};

/// Each child occupies a complete contiguous subtree.
struct FTypeNode
{
	FStringView Name;
	int32 Children = 0;
	int32 Next = 0;
	int32 Number = 0;
};

using FTypeTree = TArray<FTypeNode, TInlineAllocator<8>>;

/// Borrowed names keep the identity comparison independent of the name pool.
struct FFieldKey
{
	FStringView Name;
	int32 Number;
	int32 ArrayIndex;

	bool operator<(const FFieldKey& Other) const
	{
		const int32 Order = Name.Compare(Other.Name, ESearchCase::IgnoreCase);
		if (Order != 0)
		{
			return Order < 0;
		}
		return Number == Other.Number ? ArrayIndex < Other.ArrayIndex : Number < Other.Number;
	}
};

int32 ScalarSize(const FTypeNode& Type)
{
	const FStringView Name = Type.Name;
	if (Name == TEXT("Int8Property") || (Name == TEXT("ByteProperty") && !Type.Children))
	{
		return 1;
	}
	if (Name == TEXT("Int16Property") || Name == TEXT("UInt16Property"))
	{
		return 2;
	}
	if (Name == TEXT("IntProperty") || Name == TEXT("Int32Property") || Name == TEXT("UInt32Property") ||
	    Name == TEXT("FloatProperty"))
	{
		return 4;
	}
	if (Name == TEXT("Int64Property") || Name == TEXT("UInt64Property") || Name == TEXT("DoubleProperty"))
	{
		return 8;
	}
	return Name == TEXT("LazyObjectProperty") ? 16 : 0;
}

int32 NativeWidth(FStringView Name)
{
	if (Name == TEXT("Color"))
	{
		return 4;
	}
	if (Name == TEXT("DateTime") || Name == TEXT("Timespan") || Name == TEXT("IntPoint") || Name == TEXT("Vector2f") ||
	    Name == TEXT("FrameRate"))
	{
		return 8;
	}
	if (Name == TEXT("Vector3f") || Name == TEXT("IntVector") || Name == TEXT("Rotator3f"))
	{
		return 12;
	}
	if (Name == TEXT("Guid") || Name == TEXT("LinearColor") || Name == TEXT("Vector2D") || Name == TEXT("Vector2d") ||
	    Name == TEXT("Vector4f") || Name == TEXT("Quat4f"))
	{
		return 16;
	}
	if (Name == TEXT("Vector") || Name == TEXT("Vector3d") || Name == TEXT("Rotator") || Name == TEXT("Rotator3d"))
	{
		return 24;
	}
	if (Name == TEXT("Quat") || Name == TEXT("Quat4d") || Name == TEXT("Vector4") || Name == TEXT("Vector4d") ||
	    Name == TEXT("Plane"))
	{
		return 32;
	}
	return 0;
}

/// The four per-platform structs have a cooked marker plus their value.
uint8 PlatformType(FStringView Name)
{
	using PerPlatform::EType;
	if (Name == TEXT("PerPlatformInt"))
	{
		return static_cast<uint8>(EType::Int);
	}
	if (Name == TEXT("PerPlatformFloat"))
	{
		return static_cast<uint8>(EType::Float);
	}
	if (Name == TEXT("PerPlatformBool"))
	{
		return static_cast<uint8>(EType::Bool);
	}
	return Name == TEXT("PerPlatformFrameRate") ? static_cast<uint8>(EType::FrameRate) : 0;
}

// The graph pass resolves cross-package imports to public exports and
// checks their class. External imports still require the host contract.
bool TextureObject(const FPortablePackage& Package, int32 Ref, const FString& Path, bool bAtlas)
{
	const TCHAR* ClassName = bAtlas ? Texture::CurveAtlasClass : TEXT("Texture2D");
	if (Ref < 0)
	{
		const FPortableImport& Texture = Package.Imports[-Ref - 1];
		if (Texture.Outer >= 0 || Texture.ClassPackage != TEXT("/Script/Engine") || Texture.ClassName != ClassName)
		{
			return false;
		}
		const FPortableImport& Root = Package.Imports[-Texture.Outer - 1];
		return !Root.Outer &&
		       (Root.ObjectName + TEXT(".") + Texture.ObjectName).ToLower().Equals(Path, ESearchCase::CaseSensitive);
	}
	if (!Ref)
	{
		return false;
	}
	const FPortableExport& Texture = Package.Exports[Ref - 1];
	if (Texture.Outer || Texture.Class >= 0 || (Texture.ObjectFlags & (RF_ClassDefaultObject | RF_ArchetypeObject)))
	{
		return false;
	}
	const FPortableImport& Type = Package.Imports[-Texture.Class - 1];
	return Type.ObjectName == ClassName && Package.Imports[-Type.Outer - 1].ObjectName == TEXT("/Script/Engine") &&
	       (Package.PackageName + TEXT(".") + Texture.ObjectName).ToLower().Equals(Path, ESearchCase::CaseSensitive);
}

FString SymbolName(const FPortablePackage& Package, const FRelocation& Symbol)
{
	const FString& Name = Package.Names[Symbol.Index];
	return Symbol.Number ? Name + TEXT("_") + FString::FromInt(Symbol.Number - 1) : Name;
}

// An FName's number is stored separately from its comparison string.
// Reject a packed suffix disguised as part of an unnumbered string.
bool ParameterSymbol(const FPortablePackage& Package, const FRelocation& Symbol, FString& Decoded)
{
	if (Symbol.Kind != ERelocation::Name)
	{
		return false;
	}
	Decoded = SymbolName(Package, Symbol);
	const FStringView Expected(Decoded);
	int32 Start = Expected.Len();
	while (Start && Expected[Start - 1] >= '0' && Expected[Start - 1] <= '9')
	{
		--Start;
	}
	const int32 Digits = Expected.Len() - Start;
	if (Start && Digits && Digits <= 10 && Expected[Start - 1] == '_' && (Digits == 1 || Expected[Start] != '0'))
	{
		int64 Value = 0;
		for (int32 I = Start; I < Expected.Len(); ++I)
		{
			Value = Value * 10 + Expected[I] - '0';
		}
		if (Value < MAX_int32)
		{
			return Symbol.Number == Value + 1;
		}
	}
	return !Symbol.Number;
}

// The ordinary shader uses index zero. PBR maps use the order of
// ReferencedTextures. Their parameter set has its own independent order.
bool TextureBindings(const FPortablePackage& Package, TConstArrayView<uint8> Bytes,
                     TConstArrayView<FPropertySpan> Fields, const SurfaceIR::FProgram& Surface)
{
	const bool bAdditive = Surface.Kind == SurfaceIR::EKind::AdditiveTexture;
	const bool bTexture = bAdditive || Surface.Kind == SurfaceIR::EKind::UnlitTexture;
	const bool bTable = Surface.Normal.Index != INDEX_NONE || Surface.ORM.Index != INDEX_NONE ||
	                    Surface.HasCoverageTexture() || Surface.HasEmissionTexture() || Surface.HasTextureSwitch();
	int32 DefaultCount = 0;
	TArray<const FString*, TInlineAllocator<SurfaceIR::TextureRoleCount>> Paths;
	TSet<int32> AtlasIndices;
	if (bTable)
	{
		for (int32 Role = 0; Role < SurfaceIR::TextureRoleCount; ++Role)
		{
			for (int32 I = 0; I <= Surface.Routes[Role].Extras.Num(); ++I)
			{
				const auto Binding = Surface.Texture(Role, I);
				if (Binding.Index == INDEX_NONE)
				{
					continue;
				}
				if (Binding.Index < 0 || Binding.Index >= SurfaceIR::MaxTextureBindings)
				{
					return false;
				}
				if (Binding.Index >= Paths.Num())
				{
					Paths.SetNumZeroed(Binding.Index + 1);
				}
				if (Paths[Binding.Index] && *Paths[Binding.Index] != Binding.Path)
				{
					return false;
				}
				Paths[Binding.Index] = &Binding.Path;
				if (Binding.Atlas.IsSet())
				{
					AtlasIndices.Add(Binding.Index);
				}
				DefaultCount += int32(!Binding.Parameter.IsEmpty());
			}
		}
	}
	bool bBound = false;
	bool bHasDefault = false;
	for (const FPropertySpan& Field : Fields)
	{
		const auto Is = [&Field](FStringView Name) { return Field.Name.Equals(Name, ESearchCase::IgnoreCase); };
		const bool bIndex = Is(TEXT("ReferencedTextures"));
		const bool bDefault = Is(TEXT("TextureValues"));
		if (!bIndex && !bDefault && !Is(TEXT("ReferencedTextureCollections")) && !Is(TEXT("TextureCollectionValues")) &&
		    !Is(TEXT("RuntimeVirtualTextureValues")) && !Is(TEXT("SparseVolumeTextureValues")) &&
		    !Is(TEXT("FontValues")))
		{
			continue;
		}
		if (Field.bSkipped || Field.Number || Field.ArrayIndex || Field.Type != TEXT("ArrayProperty") || Field.Size < 4)
		{
			return false;
		}
		if (bAdditive)
		{
			const bool bObject = bIndex || Is(TEXT("ReferencedTextureCollections"));
			if (Field.Parameter != (bObject ? TEXT("ObjectProperty") : TEXT("SoftObjectProperty")))
			{
				return false;
			}
		}
		const uint8* Data = Bytes.GetData() + Field.Offset;
		const int32 Count = FPlatformMemory::ReadUnaligned<int32>(Data);
		if (!Count)
		{
			if (Field.Size != 4 || !Field.Relocations.IsEmpty())
			{
				return false;
			}
			continue;
		}
		if (bTable)
		{
			const auto Symbols = Field.Relocations;
			if (bIndex)
			{
				const int32 Expected = Paths.Num();
				if (bBound || Count != Expected || Symbols.Num() != Count || Field.Size != 4 + Count * 4)
				{
					return false;
				}
				for (int32 I = 0; I < Count; ++I)
				{
					if (!Paths[I] || Symbols[I].Kind != ERelocation::Object ||
					    Symbols[I].Offset != Field.Offset + 4 + I * 4 ||
					    !TextureObject(Package, Symbols[I].Index, *Paths[I], AtlasIndices.Contains(I)))
					{
						return false;
					}
				}
				bBound = true;
			}
			else
			{
				// NamedBindings resolves the parallel soft references after
				// reading the actual parameter set order.
				if (!bDefault || bHasDefault || Count != DefaultCount || Field.Size != 4 + Count * 20 ||
				    Symbols.Num() != Count * 2)
				{
					return false;
				}
				bHasDefault = true;
			}
			continue;
		}
		if (!bTexture || Count != 1)
		{
			return false;
		}
		const auto Symbols = Field.Relocations;
		if (bIndex)
		{
			if (bBound || Field.Parameter != TEXT("ObjectProperty") || Field.Size != 8 || Symbols.Num() != 1 ||
			    Symbols[0].Kind != ERelocation::Object || Symbols[0].Offset != Field.Offset + 4 ||
			    !TextureObject(Package, Symbols[0].Index, Surface.TexturePath, Surface.Atlas.IsSet()))
			{
				return false;
			}
			bBound = true;
		}
		else
		{
			// Package FName, asset FName and an empty subobject string.
			if (!bDefault || Field.Parameter != TEXT("SoftObjectProperty") || Field.Size != 24 || Symbols.Num() != 2 ||
			    Symbols[0].Kind != ERelocation::Name || Symbols[1].Kind != ERelocation::Name ||
			    Symbols[0].Offset != Field.Offset + 4 || Symbols[1].Offset != Field.Offset + 12 ||
			    FPlatformMemory::ReadUnaligned<int32>(Data + 20) != 0)
			{
				return false;
			}
			bHasDefault = true;
			FString PackageName, AssetName;
			if (bAdditive)
			{
				if (!ParameterSymbol(Package, Symbols[0], PackageName) ||
				    !ParameterSymbol(Package, Symbols[1], AssetName))
				{
					return false;
				}
			}
			else
			{
				PackageName = SymbolName(Package, Symbols[0]);
				AssetName = SymbolName(Package, Symbols[1]);
			}
			const FString Path = PackageName + TEXT(".") + AssetName;
			if (!Path.ToLower().Equals(Surface.TexturePath, ESearchCase::CaseSensitive))
			{
				return false;
			}
		}
	}
	if (bTable)
	{
		return bBound && bHasDefault == (DefaultCount != 0);
	}
	// A literal additive sample has no parameter default entry.
	return bBound == bTexture && (bAdditive ? bHasDefault == !Surface.TextureParameter.IsEmpty()
	                                        : Surface.TextureParameter.IsEmpty() || bHasDefault);
}

bool GlobalParameter(const FPortablePackage& Package, TConstArrayView<uint8> Bytes,
                     TConstArrayView<FPropertySpan> Fields, FString& Decoded)
{
	if (Fields.Num() != 3)
	{
		return false;
	}
	for (const FPropertySpan& Field : Fields)
	{
		if (Field.Number || Field.ArrayIndex || Field.bSkipped)
		{
			return false;
		}
		if (Field.Name.Equals(TEXT("Index"), ESearchCase::IgnoreCase))
		{
			if (Field.Type != TEXT("IntProperty") || Field.Size != 4 || !Field.Relocations.IsEmpty() ||
			    FPlatformMemory::ReadUnaligned<int32>(Bytes.GetData() + Field.Offset) != INDEX_NONE)
			{
				return false;
			}
			continue;
		}
		if (Field.Size != 8 || Field.Relocations.Num() != 1 || Field.Relocations[0].Offset != Field.Offset)
		{
			return false;
		}
		const FRelocation& Symbol = Field.Relocations[0];
		if (Field.Name.Equals(TEXT("Name"), ESearchCase::IgnoreCase))
		{
			if (Field.Type != TEXT("NameProperty") || !ParameterSymbol(Package, Symbol, Decoded))
			{
				return false;
			}
		}
		else if (!Field.Name.Equals(TEXT("Association"), ESearchCase::IgnoreCase) ||
		         Field.Type != TEXT("ByteProperty") || Field.Parameter != TEXT("EMaterialParameterAssociation") ||
		         Symbol.Kind != ERelocation::Name || Symbol.Number ||
		         Package.Names[Symbol.Index] != TEXT("GlobalParameter"))
		{
			return false;
		}
	}
	return true;
}

// Bind each name to the exact default carried by its source leaf.
struct FCachedParameter
{
	FStringView Name;
	const void* DefaultValue;
};

using FParameterList = TArray<FCachedParameter, TInlineAllocator<2>>;

// The cache's value and primitive index arrays use the serialized
// order of the corresponding parameter set. Primitive data must stay
// disabled so instance overrides remain authoritative.
bool NumericValues(TConstArrayView<uint8> Bytes, const FPropertySpan& Field, FStringView Type,
                   TConstArrayView<FCachedParameter> Parameters, int32 Width, bool bPrimitive)
{
	if (Field.bSkipped || Field.Number || Field.ArrayIndex || Field.Type != TEXT("ArrayProperty") ||
	    Field.Parameter != Type || !Field.Relocations.IsEmpty() || Field.Size != 4 + Parameters.Num() * Width)
	{
		return false;
	}
	const uint8* Data = Bytes.GetData() + Field.Offset;
	if (FPlatformMemory::ReadUnaligned<int32>(Data) != Parameters.Num())
	{
		return false;
	}
	const int32 NoPrimitive = INDEX_NONE;
	Data += 4;
	for (const FCachedParameter& Parameter : Parameters)
	{
		const void* Expected = bPrimitive ? &NoPrimitive : Parameter.DefaultValue;
		if (!Expected || FMemory::Memcmp(Data, Expected, Width))
		{
			return false;
		}
		Data += Width;
	}
	return true;
}

/** @brief One bounded cursor is shared by all nested property readers.
 * Restrict the limit to the current value before following any length or
 * reference.
 */
class FTagReader
{
public:
	FTagReader(const FPortablePackage& Source, const FPortableExport& Object)
	    : Package(Source), Bytes(Object.Data), Fixups(Object.Relocations), Pos(Object.ScriptStart),
	      Limit(Object.ScriptEnd), Next(Algo::LowerBoundBy(Fixups, Pos, &FRelocation::Offset))
	{
	}

	int32 Tell() const
	{
		return Pos;
	}

	bool Region(int32 Begin, int32 End)
	{
		Pos = Begin;
		Limit = End;
		Next = Algo::LowerBoundBy(Fixups, Pos, &FRelocation::Offset);
		return Fields(nullptr, 0) && Pos == Limit;
	}

	bool Root(TArray<FPropertySpan>& Spans)
	{
		uint8 Control, Operation;
		return Read(Control) && (!Control || (Control == 2 && Read(Operation) && Operation <= 5)) &&
		       Fields(&Spans, 0) && Pos == Limit;
	}

	bool LodMaterialMaps(const FPropertySpan& Field, int32 NumLods, TArray<FPropertySpan>& Maps)
	{
		if (Field.Type != TEXT("ArrayProperty") || Field.Parameter != TEXT("StructProperty") || Field.ArrayIndex ||
		    Field.Size < 4)
		{
			return false;
		}
		Pos = Field.Offset;
		Limit = Field.Offset + Field.Size;
		Next = Algo::LowerBoundBy(Fixups, Pos, &FRelocation::Offset);
		int32 Count;
		if (!Read(Count) || Count != NumLods)
		{
			return false;
		}
		Maps.SetNum(Count);
		for (FPropertySpan& Map : Maps)
		{
			TArray<FPropertySpan> Members;
			if (!Fields(&Members, 0))
			{
				return false;
			}
			for (const FPropertySpan& Member : Members)
			{
				if (!Member.Number && !Member.bSkipped && !Member.ArrayIndex &&
				    Member.Name.Equals(TEXT("LODMaterialMap"), ESearchCase::IgnoreCase))
				{
					Map = Member;
				}
			}
		}
		return Pos == Limit;
	}

	FSurfaceBinding SurfaceBinding;

	bool NativeTags(const FPortableExport& Object, TConstArrayView<FPropertySpan> Spans)
	{
		if (Object.Class >= 0 || (Object.ObjectFlags & RF_ClassDefaultObject))
		{
			return true;
		}
		const auto& Type = Package.Imports[-Object.Class - 1];
		const FString& Class = Type.ObjectName;
		if (Package.Imports[-Type.Outer - 1].ObjectName != TEXT("/Script/Engine") ||
		    (Class != TEXT("DataTable") && Class != TEXT("CurveTable") && Class != TEXT("MaterialInstanceConstant") &&
		     Class != TEXT("Material")))
		{
			return true;
		}
		// These classes append secondary tagged regions after their object
		// GUID. They are outside the primary script property markers.
		Limit = Bytes.Num();
		uint32 HasGuid;
		if (Object.ScriptStart || !Read(HasGuid) || HasGuid > 1 || (HasGuid && !Skip(16)))
		{
			return false;
		}
		if (Class == TEXT("DataTable") || Class == TEXT("CurveTable"))
		{
			return Rows(Class == TEXT("CurveTable")) && Pos == Limit;
		}
		return Material(Class == TEXT("MaterialInstanceConstant"), Spans) && Pos == Limit;
	}

private:
	bool Rows(bool bCurve)
	{
		int32 Count;
		uint8 Mode;
		if (!Read(Count) || Count < 0 || Count > MaxElements || Count > (Limit - Pos) / 16 ||
		    (bCurve && (!Read(Mode) || Mode > 2 || (Count && !Mode))))
		{
			return false;
		}
		TArray<FFieldKey> RowsSeen;
		RowsSeen.Reserve(Count);
		for (int32 I = 0; I < Count; ++I)
		{
			const auto* Token = Symbol(ERelocation::Name, 8);
			if (!Token || (!Token->Number && Package.Names[Token->Index] == TEXT("None")) || !Fields(nullptr, 0))
			{
				return false;
			}
			RowsSeen.Add({FStringView(Package.Names[Token->Index]), Token->Number, 0});
		}
		RowsSeen.Sort();
		for (int32 I = 1; I < RowsSeen.Num(); ++I)
		{
			if (!(RowsSeen[I - 1] < RowsSeen[I]))
			{
				return false;
			}
		}
		return true;
	}

	// A complete ParameterInfoSet has no removals. Reorder the bounded
	// list as symbols arrive. Each name can match an unused entry once.
	bool ParameterSet(const FPropertySpan& Entry, FParameterList& Expected)
	{
		if (Entry.Type != TEXT("StructProperty") || Entry.Parameter != TEXT("MaterialCachedParameterEntry") ||
		    Entry.Number || Entry.bSkipped)
		{
			return false;
		}
		Pos = Entry.Offset;
		Limit = Entry.Offset + Entry.Size;
		Next = Algo::LowerBoundBy(Fixups, Pos, &FRelocation::Offset);
		const FRelocation* Name = Symbol(ERelocation::Name, 8);
		FTypeTree Type;
		int32 Size, Removed, Count;
		uint8 Flags;
		if (!Name || Name->Number || Package.Names[Name->Index] != TEXT("ParameterInfoSet") || !ReadType(Type, 0) ||
		    Type.Num() != 4 || Type[0].Name != TEXT("SetProperty") || Type[1].Name != TEXT("StructProperty") ||
		    Type[2].Name != TEXT("MaterialParameterInfo") || Type[3].Name != TEXT("/Script/Engine") ||
		    Type[0].Children != 1 || Type[1].Children != 1 || Type[2].Children != 1 || Type[1].Number ||
		    Type[2].Number || Type[3].Number || !Read(Size) || !Read(Flags) || Flags || Size != Limit - Pos - 8 ||
		    !Read(Removed) || Removed || !Read(Count) || Count != Expected.Num())
		{
			return false;
		}
		for (int32 Position = 0; Position < Count; ++Position)
		{
			TArray<FPropertySpan> Info;
			FString Actual;
			if (!Fields(&Info, 2) || !GlobalParameter(Package, Bytes, Info, Actual))
			{
				return false;
			}
			int32 Match = Position;
			while (Match < Count && !Expected[Match].Name.Equals(FStringView(Actual), ESearchCase::IgnoreCase))
			{
				++Match;
			}
			if (Match == Count)
			{
				return false;
			}
			if (Match != Position)
			{
				Expected.Swap(Position, Match);
			}
		}
		const FRelocation* End = Symbol(ERelocation::Name, 8);
		return End && !End->Number && Package.Names[End->Index] == TEXT("None") && Pos == Limit;
	}

	bool NamedBindings(TConstArrayView<FPropertySpan> Expressions, const SurfaceIR::FProgram& Surface,
	                   bool bMulti) const
	{
		constexpr int32 NumRuntime = 9;
		FParameterList Lists[NumRuntime];
		FParameterList& Scalars = Lists[0];
		FParameterList& Vectors = Lists[1];
		const bool bAdditive = Surface.Kind == SurfaceIR::EKind::AdditiveTexture;
		const bool bCheckIndices = bMulti || bAdditive;
		const auto* Recipe = Surface.Template.Num() == SurfaceIR::SurfaceSelectorSize
		                         ? SurfaceIR::TextureSurface(Surface.Template[0])
		                         : nullptr;
		if (bMulti)
		{
			// Decode already established unique bindings and typed leaves.
			for (const SurfaceIR::FNumericInput& Input : Surface.NumericInputs)
			{
				const SurfaceIR::FNode& Node = Surface.Nodes[Input.Node];
				if (Node.Op == SurfaceIR::EOperation::Scalar)
				{
					Scalars.Add({FStringView(Input.Name), &Node.Literal.R});
				}
				else if (Node.Op == SurfaceIR::EOperation::RGBA)
				{
					Vectors.Add({FStringView(Input.Name), &Node.Literal});
				}
				else
				{
					return false;
				}
			}
		}
		else
		{
			if (!Surface.ColorParameter.IsEmpty())
			{
				const int32 Node = Surface.Color;
				Vectors.Add({FStringView(Surface.ColorParameter), &Surface.Nodes[Node].Literal});
			}
			if (!Surface.RoughnessParameter.IsEmpty())
			{
				const int32 Node = Surface.Roughness;
				Scalars.Add({FStringView(Surface.RoughnessParameter), &Surface.Nodes[Node].Literal.R});
			}
		}
		// The engine orders the parameter set independently of the hard
		// references. Even an inactive override owns a default in this set.
		for (int32 Role = 0; Role < SurfaceIR::TextureRoleCount; ++Role)
		{
			for (int32 I = 0; I <= Surface.Routes[Role].Extras.Num(); ++I)
			{
				const auto Binding = Surface.Texture(Role, I);
				if (!Binding.Parameter.IsEmpty())
				{
					Lists[3].Add({FStringView(Binding.Parameter), &Binding.Path});
				}
			}
		}

		// Tags need not place the sets ahead of the value arrays. Resolve
		// every set before checking the parallel arrays in a second pass.
		FTagReader Nested(*this);
		bool Seen[NumRuntime]{};
		int32 Entries = 0;
		for (const FPropertySpan& Field : Expressions)
		{
			if (Field.Name.Equals(TEXT("RuntimeEntries"), ESearchCase::IgnoreCase))
			{
				const int32 Index = Field.ArrayIndex;
				if (Index < 0 || Index >= NumRuntime || Seen[Index] || !Nested.ParameterSet(Field, Lists[Index]))
				{
					return false;
				}
				Seen[Index] = true;
				++Entries;
			}
		}
		if (Entries != NumRuntime)
		{
			return false;
		}

		bool bFoundColor = false, bFoundScalar = false;
		bool bColorIndex = false, bScalarIndex = false;
		for (const FPropertySpan& Field : Expressions)
		{
			const auto Is = [&Field](FStringView Name) { return Field.Name.Equals(Name, ESearchCase::IgnoreCase); };
			if (Is(TEXT("TextureValues")) &&
			    (Surface.Normal.Index != INDEX_NONE || Surface.ORM.Index != INDEX_NONE ||
			     Surface.HasCoverageTexture() || Surface.HasEmissionTexture() || Surface.HasTextureSwitch()))
			{
				const int32 Count = Lists[3].Num();
				if (Field.Size != 4 + 20 * Count || Field.Relocations.Num() != Count * 2 ||
				    FPlatformMemory::ReadUnaligned<int32>(Bytes.GetData() + Field.Offset) != Count)
				{
					return false;
				}
				for (int32 I = 0; I < Count; ++I)
				{
					const int32 At = Field.Offset + 4 + 20 * I;
					const auto& Owner = Field.Relocations[2 * I];
					const auto& Object = Field.Relocations[2 * I + 1];
					FString PackageName, AssetName;
					if (Owner.Kind != ERelocation::Name || Owner.Offset != At || Object.Kind != ERelocation::Name ||
					    Object.Offset != At + 8 || !ParameterSymbol(Package, Owner, PackageName) ||
					    !ParameterSymbol(Package, Object, AssetName) ||
					    FPlatformMemory::ReadUnaligned<int32>(Bytes.GetData() + At + 16) != 0 ||
					    (PackageName + TEXT(".") + AssetName).ToLower() !=
					        *static_cast<const FString*>(Lists[3][I].DefaultValue))
					{
						return false;
					}
				}
			}
			else if (Is(TEXT("VectorValues")))
			{
				if ((bCheckIndices && Field.ElementStruct != TEXT("LinearColor")) ||
				    !NumericValues(Bytes, Field, TEXT("StructProperty"), Vectors, sizeof(FLinearColor), false))
				{
					return false;
				}
				bFoundColor = true;
			}
			else if (Is(TEXT("ScalarValues")))
			{
				if (!NumericValues(Bytes, Field, TEXT("FloatProperty"), Scalars, sizeof(float), false))
				{
					return false;
				}
				bFoundScalar = true;
			}
			else if (Is(TEXT("VectorPrimitiveDataIndexValues")) || Is(TEXT("ScalarPrimitiveDataIndexValues")))
			{
				const bool bVector = Is(TEXT("VectorPrimitiveDataIndexValues"));
				bColorIndex |= bVector;
				bScalarIndex |= !bVector;
				if (!NumericValues(Bytes, Field, TEXT("IntProperty"), bVector ? Vectors : Scalars, sizeof(int32), true))
				{
					return false;
				}
			}
			else if (bCheckIndices && (Is(TEXT("DoubleVectorValues")) || Is(TEXT("StaticSwitchValues")) ||
			                           Is(TEXT("DynamicSwitchValues")) || Is(TEXT("FontPageValues"))))
			{
				const FStringView Type = Is(TEXT("DoubleVectorValues")) ? TEXT("StructProperty")
				                         : Is(TEXT("FontPageValues"))   ? TEXT("IntProperty")
				                                                        : TEXT("BoolProperty");
				if (!NumericValues(Bytes, Field, Type, {}, 0, false))
				{
					return false;
				}
			}
			else if (Recipe && (Recipe->bParticle || Recipe->bParticleOpacity) &&
			         Is(TEXT("ReferencedExternalCodeExpressionClasses")))
			{
				// ParticleColor is an engine class, never a Mod-provided
				// external expression. Some cooks omit this reference.
				if (Field.bSkipped || Field.Number || Field.ArrayIndex || Field.Type != TEXT("ArrayProperty") ||
				    Field.Size < 4 || Field.Size > 8)
				{
					return false;
				}
				const int32 Count = FPlatformMemory::ReadUnaligned<int32>(Bytes.GetData() + Field.Offset);
				if (!Count && Field.Size == 4 && Field.Relocations.IsEmpty())
				{
					continue;
				}
				if (Count != 1 || Field.Size != 8 || Field.Relocations.Num() != 1)
				{
					return false;
				}
				const auto& Fixup = Field.Relocations[0];
				if (Fixup.Kind != ERelocation::Object || Fixup.Offset != Field.Offset + 4 || Fixup.Index >= 0)
				{
					return false;
				}
				const auto& Import = Package.Imports[-Fixup.Index - 1];
				if (Import.Outer >= 0 || Import.ClassPackage != TEXT("/Script/CoreUObject") ||
				    Import.ClassName != TEXT("Class") || Import.ObjectName != TEXT("MaterialExpressionParticleColor") ||
				    Package.Imports[-Import.Outer - 1].ObjectName != TEXT("/Script/Engine"))
				{
					return false;
				}
			}
			else if ((bMulti || bAdditive) &&
			         (Is(TEXT("DynamicParameterNames")) || Is(TEXT("ParameterCollectionInfos")) ||
			          Is(TEXT("ReferencedExternalCodeExpressionClasses")) || (bAdditive && Is(TEXT("FunctionInfos")))))
			{
				if (Field.bSkipped || Field.Number || Field.ArrayIndex || Field.Type != TEXT("ArrayProperty") ||
				    !Field.Relocations.IsEmpty() || Field.Size != 4 ||
				    FPlatformMemory::ReadUnaligned<int32>(Bytes.GetData() + Field.Offset) != 0)
				{
					return false;
				}
			}
		}
		return (Vectors.IsEmpty() || (bFoundColor && (!bCheckIndices || bColorIndex))) &&
		       (Scalars.IsEmpty() || (bFoundScalar && (!bCheckIndices || bScalarIndex)));
	}

	// UE 5.6 stores these TEnumAsByte fields as a typed byte tag followed
	// by an FName. A raw byte would bypass the enum identity check.
	bool MaterialEnum(const FPropertySpan& Span, FStringView Enum, FStringView Value) const
	{
		if (Span.Number || Span.ArrayIndex || Span.bSkipped || Span.Type != TEXT("ByteProperty") ||
		    Span.Parameter != Enum || Span.Size != 8 || Span.Relocations.Num() != 1)
		{
			return false;
		}
		const FRelocation& Name = Span.Relocations[0];
		return Name.Kind == ERelocation::Name && Name.Offset == Span.Offset && !Name.Number &&
		       Value.Equals(Package.Names[Name.Index], ESearchCase::IgnoreCase);
	}

	// The cached shading mask and the editable model must agree.
	bool ShadingMask(const FPropertySpan& Span, uint16 Expected) const
	{
		if (Span.Number || Span.ArrayIndex || Span.bSkipped || Span.Type != TEXT("StructProperty") ||
		    Span.Parameter != TEXT("MaterialShadingModelField"))
		{
			return false;
		}
		FTagReader Nested(*this);
		Nested.Pos = Span.Offset;
		Nested.Limit = Span.Offset + Span.Size;
		Nested.Next = Algo::LowerBoundBy(Fixups, Span.Offset, &FRelocation::Offset);
		TArray<FPropertySpan> Mask;
		if (!Nested.Fields(&Mask, 1) || Nested.Pos != Nested.Limit || Mask.Num() != 1)
		{
			return false;
		}
		const FPropertySpan& Field = Mask[0];
		return Field.Name.Equals(TEXT("ShadingModelField"), ESearchCase::IgnoreCase) && !Field.Number &&
		       !Field.ArrayIndex && !Field.bSkipped && Field.Type == TEXT("UInt16Property") && Field.Size == 2 &&
		       Field.Relocations.IsEmpty() &&
		       FPlatformMemory::ReadUnaligned<uint16>(Bytes.GetData() + Field.Offset) == Expected;
	}

	bool TexturedProperties(TConstArrayView<FPropertySpan> Spans, const SurfaceIR::FTextureSurface* Recipe,
	                        const SurfaceIR::FProgram& Surface) const
	{
		using EBlend = SurfaceIR::ESurfaceBlend;
		// The engine template uses a two-sided additive shader.
		const auto Blend = Recipe ? Recipe->Blend : EBlend::Additive;
		const bool bLit = Recipe && Recipe->bLit;
		const bool bUI = Recipe && Recipe->bUI;
		const bool bFront = !Recipe || Recipe->bBeforeDOF || (Surface.DeclaredFlags() & SurfaceIR::OpacityBeforeDOF);
		const bool bBoth = !Recipe || Recipe->bTwoSided;
		const bool bTransparent = SurfaceIR::UsesOpacity(Blend) || Surface.HasBlendInputs();
		const TCHAR* BlendName = Blend == EBlend::Opaque        ? TEXT("BLEND_Opaque")
		                         : Blend == EBlend::Masked      ? TEXT("BLEND_Masked")
		                         : Blend == EBlend::Translucent ? TEXT("BLEND_Translucent")
		                                                        : TEXT("BLEND_Additive");
		// Omitted delta tags come from the native Material CDO.
		bool bDomain = !bUI, bBlend = Blend == EBlend::Opaque, bTwoSided = !bBoth;
		bool bModel = bLit, bMask = bLit, bPass = !bFront;
		bool bClip = false;
		bool bAssumeOpaque = false;
		bool bAuthoredMask = false;
		const bool bCoverage = (Surface.DeclaredFlags() & SurfaceIR::AlphaToCoverage) != 0;
		bool bCoverageTag = false;
		for (const FPropertySpan& Span : Spans)
		{
			const auto Is = [&Span](FStringView Name) { return Span.Name.Equals(Name, ESearchCase::IgnoreCase); };
			if (Is(TEXT("MaterialDomain")))
			{
				if (!MaterialEnum(Span, TEXT("EMaterialDomain"), bUI ? TEXT("MD_UI") : TEXT("MD_Surface")))
				{
					return false;
				}
				bDomain = true;
			}
			else if (Is(TEXT("BlendMode")))
			{
				bAuthoredMask = MaterialEnum(Span, TEXT("EBlendMode"), TEXT("BLEND_Masked"));
				if (!MaterialEnum(Span, TEXT("EBlendMode"), BlendName) &&
				    !(bAuthoredMask && Blend == EBlend::Opaque && Surface.HasInactiveMask()))
				{
					return false;
				}
				bBlend = true;
			}
			else if (Is(TEXT("bCanMaskedBeAssumedOpaque")))
			{
				if (Span.Number || Span.ArrayIndex || Span.bSkipped || Span.Type != TEXT("BoolProperty"))
				{
					return false;
				}
				bAssumeOpaque = Span.bBoolValue;
			}
			else if ((Blend == EBlend::Masked || Surface.HasInactiveMask() || Surface.HasBlendInputs()) &&
			         Is(TEXT("OpacityMaskClipValue")))
			{
				if (bClip || Span.Number || Span.ArrayIndex || Span.bSkipped || Span.Type != TEXT("FloatProperty") ||
				    Span.Size != sizeof(float) || !Span.Relocations.IsEmpty() ||
				    FPlatformMemory::ReadUnaligned<float>(Bytes.GetData() + Span.Offset) != Surface.ClipValue)
				{
					return false;
				}
				bClip = true;
			}
			else if (Is(TEXT("TwoSided")))
			{
				if (Span.Number || Span.ArrayIndex || Span.bSkipped || Span.Type != TEXT("BoolProperty") ||
				    Span.bBoolValue != bBoth)
				{
					return false;
				}
				bTwoSided = true;
			}
			else if (Is(TEXT("ShadingModel")))
			{
				if (!MaterialEnum(Span, TEXT("EMaterialShadingModel"),
				                  bLit ? TEXT("MSM_DefaultLit") : TEXT("MSM_Unlit")))
				{
					return false;
				}
				bModel = true;
			}
			else if (Is(TEXT("ShadingModels")))
			{
				if (!ShadingMask(Span, bLit ? 2 : 1))
				{
					return false;
				}
				bMask = true;
			}
			else if (Is(TEXT("TranslucencyPass")))
			{
				if (!bUI && bTransparent &&
				    !MaterialEnum(Span, TEXT("EMaterialTranslucencyPass"),
				                  bFront ? TEXT("MTP_BeforeDOF") : TEXT("MTP_AfterDOF")))
				{
					return false;
				}
				bPass = true;
			}
			else if (Is(TEXT("TranslucencyLightingMode")))
			{
				if (bTransparent && !bUI &&
				    !MaterialEnum(Span, TEXT("ETranslucencyLightingMode"), TEXT("TLM_VolumetricNonDirectional")))
				{
					return false;
				}
			}
			else if (Is(TEXT("bUseAlphaToCoverage")))
			{
				if (bCoverageTag || Span.Number || Span.ArrayIndex || Span.bSkipped ||
				    Span.Type != TEXT("BoolProperty") || Span.bBoolValue != bCoverage)
				{
					return false;
				}
				bCoverageTag = true;
			}
			// Both recipes must be usable with the base's vertex factories.
			else if ((Surface.HasBlendInputs() &&
			          (Is(TEXT("bUsedWithNiagaraSprites")) || Is(TEXT("bUsedWithNiagaraRibbons")) ||
			           Is(TEXT("bUsedWithNiagaraMeshParticles")) || Is(TEXT("bUsedWithParticleSprites")) ||
			           Is(TEXT("bUsedWithMeshParticles")) ||
			           (Recipe && !Recipe->bHasTexture && Is(TEXT("bUsedWithStaticLighting"))))) ||
			         Is(TEXT("bDisableDepthTest")) || Is(TEXT("bWriteOnlyAlpha")) || Is(TEXT("bUsesDistortion")) ||
			         Is(TEXT("Wireframe")) || Is(TEXT("bIsSky")) || Is(TEXT("DitherOpacityMask")) ||
			         Is(TEXT("DitheredLODTransition")) || Is(TEXT("bCastDynamicShadowAsMasked")) ||
			         Is(TEXT("bEnableTessellation")) || Is(TEXT("bUseMaterialAttributes")))
			{
				if (Span.Number || Span.ArrayIndex || Span.bSkipped || Span.Type != TEXT("BoolProperty") ||
				    Span.bBoolValue)
				{
					return false;
				}
			}
		}
		return bDomain && bBlend && bTwoSided && bModel && bMask && bPass &&
		       (!bAuthoredMask || bAssumeOpaque == Surface.HasInactiveMask()) &&
		       (bClip || Surface.ClipValue == SurfaceIR::DefaultMaskClip) && (!bCoverage || bCoverageTag);
	}

	bool SurfaceOverrides(const FPropertySpan& Span)
	{
		if (Span.Number || Span.ArrayIndex || Span.bSkipped || Span.Type != TEXT("StructProperty") ||
		    Span.Parameter != TEXT("MaterialInstanceBasePropertyOverrides"))
		{
			return false;
		}
		FTagReader Nested(*this);
		Nested.Pos = Span.Offset;
		Nested.Limit = Span.Offset + Span.Size;
		Nested.Next = Algo::LowerBoundBy(Fixups, Span.Offset, &FRelocation::Offset);
		TArray<FPropertySpan> Overrides;
		if (!Nested.Fields(&Overrides, 1) || Nested.Pos != Nested.Limit)
		{
			return false;
		}
		for (const FPropertySpan& Field : Overrides)
		{
			const bool bTwoSided = Field.Name.Equals(TEXT("TwoSided"), ESearchCase::IgnoreCase);
			if (bTwoSided || Field.Name.StartsWith(TEXT("bOverride_"), ESearchCase::IgnoreCase))
			{
				if (Field.Number || Field.ArrayIndex || Field.bSkipped || Field.Type != TEXT("BoolProperty"))
				{
					return false;
				}
				if (bTwoSided)
				{
					SurfaceBinding.bTwoSided = Field.bBoolValue;
				}
				else if (Field.Name.Equals(TEXT("bOverride_ShadingModel"), ESearchCase::IgnoreCase))
				{
					SurfaceBinding.bOverrideShading = Field.bBoolValue;
				}
				else if (Field.Name.Equals(TEXT("bOverride_BlendMode"), ESearchCase::IgnoreCase))
				{
					SurfaceBinding.bOverrideBlend = Field.bBoolValue;
				}
				else if (Field.Name.Equals(TEXT("bOverride_TwoSided"), ESearchCase::IgnoreCase))
				{
					SurfaceBinding.bOverrideTwoSided = Field.bBoolValue;
				}
				else if (Field.Name.Equals(TEXT("bOverride_OpacityMaskClipValue"), ESearchCase::IgnoreCase))
				{
					SurfaceBinding.bOverrideClip = Field.bBoolValue;
				}
				else if (Field.bBoolValue)
				{
					return false;
				}
			}
			else if (Field.Name.Equals(TEXT("ShadingModel"), ESearchCase::IgnoreCase))
			{
				SurfaceBinding.bLit = MaterialEnum(Field, TEXT("EMaterialShadingModel"), TEXT("MSM_DefaultLit"));
				if (!SurfaceBinding.bLit && !MaterialEnum(Field, TEXT("EMaterialShadingModel"), TEXT("MSM_Unlit")))
				{
					return false;
				}
			}
			else if (Field.Name.Equals(TEXT("BlendMode"), ESearchCase::IgnoreCase))
			{
				using EBlend = SurfaceIR::ESurfaceBlend;
				if (MaterialEnum(Field, TEXT("EBlendMode"), TEXT("BLEND_Opaque")))
				{
					SurfaceBinding.Blend = EBlend::Opaque;
				}
				else if (MaterialEnum(Field, TEXT("EBlendMode"), TEXT("BLEND_Masked")))
				{
					SurfaceBinding.Blend = EBlend::Masked;
				}
				else if (MaterialEnum(Field, TEXT("EBlendMode"), TEXT("BLEND_Translucent")))
				{
					SurfaceBinding.Blend = EBlend::Translucent;
				}
				else if (MaterialEnum(Field, TEXT("EBlendMode"), TEXT("BLEND_Additive")))
				{
					SurfaceBinding.Blend = EBlend::Additive;
				}
				else
				{
					return false;
				}
			}
			else if (Field.Name.Equals(TEXT("OpacityMaskClipValue"), ESearchCase::IgnoreCase))
			{
				if (Field.Number || Field.ArrayIndex || Field.bSkipped || Field.Type != TEXT("FloatProperty") ||
				    Field.Size != sizeof(float) || !Field.Relocations.IsEmpty())
				{
					return false;
				}
				SurfaceBinding.Clip = FPlatformMemory::ReadUnaligned<float>(Bytes.GetData() + Field.Offset);
			}
		}
		return !SurfaceBinding.bOverrideClip || SurfaceIR::ValidMaskClip(SurfaceBinding.Clip);
	}

	// An instance without its own shader may be an intermediate parent.
	// Other static permutations and local layer caches cannot supply the
	// base surface's ordered bindings.
	int32 SurfaceParent(TConstArrayView<FPropertySpan> Spans)
	{
		int32 Parent = 0;
		for (const FPropertySpan& Span : Spans)
		{
			if (Span.Name.Equals(TEXT("Parent"), ESearchCase::IgnoreCase))
			{
				if (Span.Number || Span.ArrayIndex || Span.bSkipped || Span.Type != TEXT("ObjectProperty") ||
				    Span.Size != 4 || Span.Relocations.Num() != 1 || Span.Relocations[0].Kind != ERelocation::Object ||
				    Span.Relocations[0].Offset != Span.Offset)
				{
					return 0;
				}
				Parent = Span.Relocations[0].Index;
			}
			else if (Span.Name.Equals(TEXT("StaticParametersRuntime"), ESearchCase::IgnoreCase) ||
			         (Span.Name.Equals(TEXT("BasePropertyOverrides"), ESearchCase::IgnoreCase) &&
			          !SurfaceOverrides(Span)))
			{
				return 0;
			}
		}
		return Parent;
	}

	bool Material(bool bInstance, TConstArrayView<FPropertySpan> Spans)
	{
		const auto* Last = !Fixups.IsEmpty() && Fixups.Last().Kind == ERelocation::Resource
		                       ? &Package.Resources[Fixups.Last().Index]
		                       : nullptr;
		const bool bCheckCache = !bInstance && Last && SurfaceIR::IsSurface(*Last);
		TArray<FPropertySpan> ExpressionFields;
		uint32 Expressions;
		if (!Read(Expressions) || Expressions > 1 || (!bInstance && !Expressions) ||
		    (Expressions && !Fields(bCheckCache ? &ExpressionFields : nullptr, 0)))
		{
			return false;
		}
		bool bNeedsProgram = !bInstance;
		if (bInstance)
		{
			uint32 Cache;
			if (!Read(Cache) || Cache != 1 || !Fields(nullptr, 0))
			{
				return false;
			}
			for (const FPropertySpan& Span : Spans)
			{
				if (!Span.Number && !Span.bSkipped &&
				    Span.Name.Equals(TEXT("bHasStaticPermutationResource"), ESearchCase::IgnoreCase))
				{
					if (Span.ArrayIndex || Span.Type != TEXT("BoolProperty"))
					{
						return false;
					}
					bNeedsProgram = Span.bBoolValue;
				}
			}
		}
		if (!bNeedsProgram)
		{
			if (!Expressions)
			{
				SurfaceBinding.Parent = SurfaceParent(Spans);
			}
			return Pos == Limit;
		}
		const auto* Program = Symbol(ERelocation::Resource, 1);
		if (!Program || Package.Resources[Program->Index].Kind != TEXT("Material"))
		{
			return false;
		}
		const FResourceSlot& Slot = Package.Resources[Program->Index];
		if (!SurfaceIR::IsSurface(Slot))
		{
			return true;
		}
		SurfaceIR::FProgram Surface;
		FString Error;
		if (Last != &Slot || !SurfaceIR::Decode(Slot, Surface, Error) || Surface.bStaticInstance != bInstance)
		{
			return false;
		}
		const auto* Recipe = Surface.Template.Num() == SurfaceIR::SurfaceSelectorSize
		                         ? SurfaceIR::TextureSurface(Surface.Template[0])
		                         : nullptr;
		if (Recipe)
		{
			SurfaceBinding.Slot = &Slot;
			if (bInstance)
			{
				SurfaceBinding.Parent = SurfaceParent(Spans);
				const bool bCanMask = !SurfaceIR::UsesOpacity(Recipe->Blend) || Surface.HasBlendInputs();
				return !Expressions && SurfaceBinding.Parent &&
				       (SurfaceBinding.bOverrideShading || SurfaceBinding.bOverrideBlend ||
				        SurfaceBinding.bOverrideClip || SurfaceBinding.bOverrideTwoSided) &&
				       (!SurfaceBinding.bOverrideShading ||
				        (Surface.HasLightingInputs() && SurfaceBinding.bLit == Recipe->bLit)) &&
				       (!SurfaceBinding.bOverrideBlend || SurfaceBinding.Blend == Recipe->Blend) &&
				       (!SurfaceBinding.bOverrideClip || (bCanMask && SurfaceBinding.Clip == Surface.ClipValue)) &&
				       (!SurfaceBinding.bOverrideTwoSided ||
				        (!Recipe->bUI && SurfaceBinding.bTwoSided == Recipe->bTwoSided));
			}
			SurfaceBinding.Recipe = Surface.Template[0];
			SurfaceBinding.bHasLightingInputs = Surface.HasLightingInputs();
			SurfaceBinding.bLit = Recipe->bLit;
			SurfaceBinding.bHasBlendInputs = Surface.HasBlendInputs();
			SurfaceBinding.Blend = Recipe->Blend;
			SurfaceBinding.Clip = Surface.ClipValue;
			SurfaceBinding.bTwoSided = Recipe->bTwoSided;
		}
		return bCheckCache && (!SurfaceIR::UsesTint(Surface.Kind) || TexturedProperties(Spans, Recipe, Surface)) &&
		       TextureBindings(Package, Bytes, ExpressionFields, Surface) &&
		       NamedBindings(ExpressionFields, Surface,
		                     !Surface.NumericInputs.IsEmpty() || Surface.Opacity != INDEX_NONE);
	}

	bool Skip(int32 Count)
	{
		if (Count < 0 || Count > Limit - Pos || (Fixups.IsValidIndex(Next) && Fixups[Next].Offset < Pos + Count))
		{
			return false;
		}
		Pos += Count;
		return true;
	}

	template <typename T> bool Read(T& Value)
	{
		if (!Skip(sizeof(T)))
		{
			return false;
		}
		Value = FPlatformMemory::ReadUnaligned<T>(Bytes.GetData() + Pos - sizeof(T));
		return true;
	}

	const FRelocation* Symbol(ERelocation Kind, int32 Width)
	{
		if (Width > Limit - Pos || !Fixups.IsValidIndex(Next) || Fixups[Next].Offset != Pos ||
		    Fixups[Next].Kind != Kind)
		{
			return nullptr;
		}
		Pos += Width;
		return &Fixups[Next++];
	}

	bool Name()
	{
		return Symbol(ERelocation::Name, 8) != nullptr;
	}

	bool ObjectRef()
	{
		int32 Null;
		return Symbol(ERelocation::Object, 4) || (Read(Null) && !Null);
	}

	bool ReadType(FTypeTree& Tree, int32 Depth)
	{
		const FRelocation* Token = Symbol(ERelocation::Name, 8);
		int32 Count;
		if (!Token || (!Depth && Token->Number) || Depth >= MaxDepth || Tree.Num() == MaxTypeNodes || !Read(Count) ||
		    Count < 0 || Count > MaxTypeNodes - Tree.Num() - 1)
		{
			return false;
		}
		const int32 At = Tree.Add(FTypeNode{FStringView(Package.Names[Token->Index]), Count, 0, Token->Number});
		for (int32 I = 0; I < Count; ++I)
		{
			if (!ReadType(Tree, Depth + 1))
			{
				return false;
			}
		}
		Tree[At].Next = Tree.Num();
		return true;
	}

	bool ReadFlags(uint8 Flags, FPropertySpan& Span, bool& Experimental)
	{
		if ((Flags & ~0x3f) || ((Flags & TrueValue) && Span.Type != TEXT("BoolProperty")) ||
		    ((Flags & HasIndex) && (!Read(Span.ArrayIndex) || Span.ArrayIndex <= 0 || Span.ArrayIndex >= MaxFields)) ||
		    ((Flags & HasGuid) && !Skip(16)))
		{
			return false;
		}
		Span.bBoolValue = (Flags & TrueValue) != 0;
		Span.bSkipped = (Flags & Skipped) != 0;
		if (Flags & HasExtensions)
		{
			uint8 Extension, Operation;
			uint32 Logic;
			if (!Read(Extension) || Extension != 2 || !Read(Operation) || Operation > 5 || !Read(Logic) || Logic > 1)
			{
				return false;
			}
			Experimental = Logic != 0;
		}
		return true;
	}

	// Size was backpatched before replacing per-platform scalars by one-byte
	// markers. Shrink the expected end as each included marker is visited.
	bool StoredEnd(int32 Size, int32& End) const
	{
		int64 Stop = int64(Pos) + Size;
		for (int32 I = Next; Fixups.IsValidIndex(I) && Fixups[I].Offset < Stop; ++I)
		{
			const auto& Fixup = Fixups[I];
			if (Fixup.Kind == ERelocation::Resource)
			{
				const int32 Width = PerPlatform::NativeSize(Package.Resources[Fixup.Index]);
				if (!Width || Width > Stop - Fixup.Offset)
				{
					return false;
				}
				Stop -= Width - 1;
			}
			else if ((Fixup.Kind == ERelocation::Name ? 8 : 4) > Stop - Fixup.Offset)
			{
				return false;
			}
		}
		if (Stop > Limit)
		{
			return false;
		}
		End = static_cast<int32>(Stop);
		return true;
	}

	bool Tag(FPropertySpan& Span, int32 Depth)
	{
		FTypeTree Type;
		int32 Size, End;
		uint8 Flags;
		bool Experimental = false;
		if (!ReadType(Type, 0))
		{
			return false;
		}
		Span.SizeOffset = Pos;
		if (!Read(Size) || Size < 0 || Size > MaxSectionSize || !Read(Flags))
		{
			return false;
		}
		Span.Type = Type[0].Name;
		if (Type[0].Children && !Type[1].Number)
		{
			Span.Parameter = Type[1].Name;
			if (Span.Type == TEXT("ArrayProperty") && Span.Parameter == TEXT("StructProperty") &&
			    Type[1].Children == 1 && !Type[2].Number)
			{
				Span.ElementStruct = Type[2].Name;
			}
		}
		if (!ReadFlags(Flags, Span, Experimental) || !StoredEnd(Size, End))
		{
			return false;
		}

		const int32 First = Next;
		Span.Offset = Pos;
		Span.Size = End - Pos;
		TGuardValue<int32> Guard(Limit, End);
		if (Span.bSkipped || Span.Type == TEXT("BoolProperty"))
		{
			return !Size && !Type[0].Children;
		}
		if (!Value(Type, 0, (Flags & Native) != 0, Experimental, true, Depth) || Pos != Limit)
		{
			return false;
		}
		Span.Relocations = Fixups.Slice(First, Next - First);
		return true;
	}

	bool Fields(TArray<FPropertySpan>* RootSpans, int32 Depth)
	{
		TArray<FFieldKey, TInlineAllocator<8>> Keys;
		for (;;)
		{
			const FRelocation* Token = Symbol(ERelocation::Name, 8);
			if (!Token)
			{
				return false;
			}
			FPropertySpan Span;
			Span.Name = Package.Names[Token->Index];
			Span.Number = Token->Number;
			if (!Span.Number && Span.Name == TEXT("None"))
			{
				break;
			}
			if (Keys.Num() >= MaxFields || --RemainingTags < 0 || !Tag(Span, Depth))
			{
				return false;
			}
			Keys.Add({Span.Name, Span.Number, Span.ArrayIndex});
			if (RootSpans)
			{
				RootSpans->Add(Span);
			}
		}
		// A field may appear once at each static array index. Duplicate tags
		// would make the validator and UE disagree on which value takes effect.
		Keys.Sort();
		for (int32 I = 1; I < Keys.Num(); ++I)
		{
			if (!(Keys[I - 1] < Keys[I]))
			{
				return false;
			}
		}
		return true;
	}

	bool SoftObject()
	{
		const FRelocation* PackageName = Symbol(ERelocation::Name, 8);
		const FRelocation* Asset = Symbol(ERelocation::Name, 8);
		if (!PackageName || !Asset)
		{
			return false;
		}
		FString Path = Package.Names[PackageName->Index];
		if (PackageName->Number)
		{
			Path += TEXT("_") + FString::FromInt(PackageName->Number - 1);
		}
		if (Path == TEXT("None"))
		{
			int32 Length;
			return !Asset->Number && Package.Names[Asset->Index] == TEXT("None") && Read(Length) && Length == 0;
		}
		if (!Path.Equals(Package.PackageName, ESearchCase::CaseSensitive) &&
		    Algo::BinarySearch(Package.SoftReferences, Path, [](const FString& A, const FString& B)
		                       { return A.Compare(B, ESearchCase::CaseSensitive) < 0; }) == INDEX_NONE)
		{
			return false;
		}
		return String(false);
	}

	bool String(bool bWide)
	{
		int32 Length;
		if (!Read(Length) || Length > MaxStringUnits || Length < (bWide ? -MaxStringUnits : 0))
		{
			return false;
		}
		const int32 Width = Length < 0 ? 2 : 1;
		return Skip(FMath::Abs(Length) * Width) &&
		       (!bWide || !Length || FMemory::MemIsZero(Bytes.GetData() + Pos - Width, Width));
	}

	bool TextArgument(int32 Depth, bool bData, bool bNumeric)
	{
		uint8 Type;
		if (!Read(Type) || (bNumeric && Type > 3))
		{
			return false;
		}
		switch (Type)
		{
		case 0: // Signed integer.
		case 3: // Double.
			return Skip(8);
		case 1:
			return !bData && Skip(8);
		case 2:
			return Skip(4);
		case 4:
			return Text(Depth + 1);
		case 5:
		{
			if (!bData)
			{
				return Skip(8);
			}
			uint8 Gender;
			return Read(Gender) && Gender <= 2;
		}
		default:
			return false;
		}
	}

	bool NumberOptions()
	{
		int32 HasOptions;
		if (!Read(HasOptions))
		{
			return false;
		}
		if (HasOptions)
		{
			uint32 Sign, Grouping;
			uint8 Rounding;
			if (HasOptions != 1 || !Read(Sign) || Sign > 1 || !Read(Grouping) || Grouping > 1 || !Read(Rounding) ||
			    Rounding > 6)
			{
				return false;
			}
			for (int32 I = 0; I < 4; ++I)
			{
				int32 Digits;
				if (!Read(Digits) || Digits < 0 || Digits > 4096)
				{
					return false;
				}
			}
		}
		return String(true);
	}

	// Text histories can contain other texts. Bound their nesting and
	// argument counts before a localization implementation sees them.
	bool Text(int32 Depth)
	{
		int8 Kind;
		if (Depth >= MaxDepth || --RemainingValues < 0 || !Skip(4) || !Read(Kind))
		{
			return false;
		}
		switch (Kind)
		{
		case -1: // Empty or culture-invariant text.
		{
			int32 Present;
			return Read(Present) && (!Present || (Present == 1 && String(true)));
		}
		case 0:
			return String(true) && String(true) && String(true);
		case 1: // Named arguments.
		case 2: // Ordered arguments.
		case 3: // Named Blueprint data.
		{
			int32 Count;
			if (!Text(Depth + 1) || !Read(Count) || Count < 0 || Count > MaxFields)
			{
				return false;
			}
			for (int32 I = 0; I < Count; ++I)
			{
				if ((Kind != 2 && !String(true)) || !TextArgument(Depth, Kind == 3, false))
				{
					return false;
				}
			}
			return true;
		}
		case 4: // Decimal number.
		case 5: // Percent.
		case 6: // Currency code and amount.
			return (Kind != 6 || String(true)) && TextArgument(Depth, false, true) && NumberOptions();
		case 7: // Date.
		case 8: // Time.
		case 9: // Date and time.
		{
			uint8 Style, Time;
			return Skip(8) && Read(Style) && Style <= 5 && (Kind != 9 || (Read(Time) && Time <= 5)) &&
			       (Kind != 9 || Style != 5 || String(true)) && String(true) && String(true);
		}
		case 10:
		{
			uint8 Transform;
			return Text(Depth + 1) && Read(Transform) && Transform <= 1;
		}
		case 11:
			return Name() && String(true);
		default:
			// Custom text generators require their own trusted protocol.
			return false;
		}
	}

	bool PlatformValue(uint8 Expected)
	{
		if (const FRelocation* Marker = Symbol(ERelocation::Resource, 1))
		{
			// StoredEnd already validated the scalar frame and its logical size.
			return Package.Resources[Marker->Index].Input[0] == Expected;
		}
		uint32 Cooked;
		if (!Read(Cooked) || Cooked != 1)
		{
			return false;
		}
		if (Expected == static_cast<uint8>(PerPlatform::EType::Bool))
		{
			uint32 ValueWord;
			return Read(ValueWord) && ValueWord <= 1;
		}
		return Skip(Expected == static_cast<uint8>(PerPlatform::EType::FrameRate) ? 8 : 4);
	}

	// Some structs supply their own binary protocol. Keep their bytes and
	// fixups inside this tag. The native adapter owns their internal schema.
	bool Opaque()
	{
		while (Fixups.IsValidIndex(Next) && Fixups[Next].Offset < Limit)
		{
			const auto& Fixup = Fixups[Next++];
			if (Fixup.Kind == ERelocation::Resource)
			{
				return false;
			}
		}
		Pos = Limit;
		return true;
	}

	bool Structure(const FTypeTree& Type, int32 Index, bool Binary, bool Bounded, int32 Depth)
	{
		if (Type[Index].Children < 1 || Type[Index].Children > 2)
		{
			return false;
		}
		if (!Binary)
		{
			return Fields(nullptr, Depth + 1);
		}
		const FStringView NameOfStruct = Type[Index + 1].Name;
		if (const uint8 Scalar = PlatformType(NameOfStruct))
		{
			return PlatformValue(Scalar);
		}
		if (const int32 Width = NativeWidth(NameOfStruct))
		{
			return Skip(Width);
		}
		if (NameOfStruct == TEXT("TopLevelAssetPath"))
		{
			return Name() && Name();
		}
		if (NameOfStruct == TEXT("SoftObjectPath") || NameOfStruct == TEXT("SoftClassPath"))
		{
			return SoftObject();
		}
		return Bounded && Opaque();
	}

	bool IsOpaque(const FTypeTree& Type, int32 Index, bool Binary) const
	{
		if (!Binary || Type[Index].Name != TEXT("StructProperty") || !Type[Index].Children)
		{
			return false;
		}
		const FStringView Struct = Type[Index + 1].Name;
		return !NativeWidth(Struct) && !PlatformType(Struct) && Struct != TEXT("TopLevelAssetPath") &&
		       Struct != TEXT("SoftObjectPath") && Struct != TEXT("SoftClassPath");
	}

	bool Group(const FTypeTree& Type, int32 Key, int32 Mapped, bool Binary, bool Bounded, int32 Depth)
	{
		int32 Count;
		if (!Read(Count) || Count < 0 || Count > Limit - Pos)
		{
			return false;
		}
		if (!Count)
		{
			return true;
		}
		if (Count > MaxElements)
		{
			// Flat scalar arrays need no element loop. Their byte length
			// still has to fit the enclosing tag exactly.
			const int32 Width = ScalarSize(Type[Key]);
			return Width && !Type[Key].Children && Mapped == INDEX_NONE && Count <= (Limit - Pos) / Width &&
			       Skip(Count * Width);
		}
		if (IsOpaque(Type, Key, Binary) || (Mapped != INDEX_NONE && IsOpaque(Type, Mapped, Binary)))
		{
			return Bounded && Count <= MaxFields && Opaque();
		}
		if (Mapped == INDEX_NONE && !Type[Key].Children)
		{
			if (const int32 Width = ScalarSize(Type[Key]))
			{
				return Skip(Width * Count);
			}
		}
		for (int32 I = 0; I < Count; ++I)
		{
			if (!Value(Type, Key, Binary, false, false, Depth + 1) ||
			    (Mapped != INDEX_NONE && !Value(Type, Mapped, Binary, false, false, Depth + 1)))
			{
				return false;
			}
		}
		return true;
	}

	bool Collection(const FTypeTree& Type, int32 Index, bool Binary, bool Experimental, bool Bounded, int32 Depth)
	{
		const bool Map = Type[Index].Name == TEXT("MapProperty");
		const bool Array = Type[Index].Name == TEXT("ArrayProperty");
		if (Type[Index].Children != (Map ? 2 : 1))
		{
			return false;
		}
		const int32 Key = Index + 1;
		const int32 Mapped = Map ? Type[Key].Next : INDEX_NONE;
		if (Experimental && (Map || Array))
		{
			// Override deltas use a -1 sentinel in place of a replacement array.
			// A removed/modified/shadowed/added series follows that sentinel.
			if (Limit - Pos >= 4 && FPlatformMemory::ReadUnaligned<int32>(Bytes.GetData() + Pos) == -1)
			{
				return Skip(4) && Group(Type, Key, INDEX_NONE, Binary, false, Depth) &&
				       Group(Type, Key, Mapped, Binary, false, Depth) &&
				       Group(Type, Key, Mapped, Binary, false, Depth) &&
				       Group(Type, Key, Mapped, Binary, Bounded, Depth);
			}
		}
		else if (!Array && !Group(Type, Key, INDEX_NONE, Binary, false, Depth))
		{
			return false;
		}
		return Group(Type, Key, Mapped, Binary, Bounded, Depth);
	}

	bool Value(const FTypeTree& Type, int32 Index, bool Binary, bool Experimental, bool Bounded, int32 Depth)
	{
		if (Depth >= MaxDepth || --RemainingValues < 0)
		{
			return false;
		}
		const FTypeNode& Node = Type[Index];
		const FStringView Kind = Node.Name;
		if (Kind == TEXT("StructProperty"))
		{
			return Structure(Type, Index, Binary, Bounded, Depth);
		}
		if (Kind == TEXT("ArrayProperty") || Kind == TEXT("SetProperty") || Kind == TEXT("MapProperty"))
		{
			return Collection(Type, Index, Binary, Experimental, Bounded, Depth);
		}
		if (Kind == TEXT("OptionalProperty"))
		{
			uint32 Present;
			return Node.Children == 1 && Read(Present) &&
			       (!Present || (Present == 1 && Value(Type, Index + 1, Binary, false, Bounded, Depth + 1)));
		}
		if (Kind == TEXT("EnumProperty") || (Kind == TEXT("ByteProperty") && Node.Children))
		{
			return Node.Children == (Kind == TEXT("EnumProperty") ? 2 : 1) && Name();
		}
		if (Node.Children)
		{
			return false;
		}
		if (const int32 Width = ScalarSize(Node))
		{
			return Skip(Width);
		}
		if (Kind == TEXT("BoolProperty"))
		{
			uint8 Bit;
			return Read(Bit) && Bit <= 1;
		}
		if (Kind == TEXT("NameProperty"))
		{
			return Name();
		}
		if (Kind == TEXT("ObjectProperty") || Kind == TEXT("ClassProperty") || Kind == TEXT("InterfaceProperty") ||
		    Kind == TEXT("WeakObjectProperty"))
		{
			return ObjectRef();
		}
		if (Kind == TEXT("SoftObjectProperty") || Kind == TEXT("SoftClassProperty"))
		{
			return SoftObject();
		}
		if (Kind == TEXT("StrProperty") || Kind == TEXT("AnsiStrProperty") || Kind == TEXT("Utf8StrProperty"))
		{
			return String(Kind == TEXT("StrProperty"));
		}
		if (Kind == TEXT("TextProperty"))
		{
			return Text(Depth);
		}
		if (Kind == TEXT("DelegateProperty"))
		{
			return ObjectRef() && Name();
		}
		if (Kind == TEXT("FieldPathProperty") || Kind == TEXT("MulticastDelegateProperty") ||
		    Kind == TEXT("MulticastInlineDelegateProperty") || Kind == TEXT("MulticastSparseDelegateProperty"))
		{
			const bool bPath = Kind == TEXT("FieldPathProperty");
			int32 Count;
			if (!Read(Count) || Count < 0 || Count > (bPath ? MaxDepth : MaxFields))
			{
				return false;
			}
			for (int32 I = 0; I < Count; ++I)
			{
				if ((!bPath && !ObjectRef()) || !Name())
				{
					return false;
				}
			}
			return !bPath || ObjectRef();
		}
		return false;
	}

	const FPortablePackage& Package;
	TConstArrayView<uint8> Bytes;
	TConstArrayView<FRelocation> Fixups;
	int32 Pos;
	int32 Limit;
	int32 Next;
	int32 RemainingTags = MaxElements;
	int32 RemainingValues = MaxElements * 4;
};
} // namespace PropertyValidation

namespace SkeletalMeshIR
{
namespace
{
// A material override is indexed by draw section. Work backwards so
// pending tag locations remain valid after each insert.
bool ExpandOverrides(FPortableExport& Object, const FPropertySpan& Span, TConstArrayView<int32> Sections, int32& Growth)
{
	if (Sections.IsEmpty() || !Span.Size)
	{
		return true;
	}
	if (Span.Type != TEXT("ArrayProperty") || Span.Parameter != TEXT("IntProperty") || !Span.Relocations.IsEmpty() ||
	    Span.Size < 4 || Span.Size > 4 * (MaxSections + 1))
	{
		return false;
	}

	const uint8* Values = Object.Data.GetData() + Span.Offset;
	const int32 Count = FPlatformMemory::ReadUnaligned<int32>(Values);
	if (Count < 0 || Count > MaxSections || Span.Size != (Count + 1) * 4)
	{
		return false;
	}
	TArray<int32> Expanded;
	for (const int32 Source : Sections)
	{
		if (Source < 0)
		{
			return false;
		}
		if (Source < Count)
		{
			Expanded.Add(FPlatformMemory::ReadUnaligned<int32>(Values + (1 + Source) * 4));
		}
	}
	const int32 Added = 4 * (Expanded.Num() - Count);
	if (Added < 0 || Added > MaxSectionSize - Object.Data.Num())
	{
		return false;
	}
	if (!Added)
	{
		return true;
	}
	const int32 NewCount = Expanded.Num();
	const int32 Size = Span.Size + Added;
	const int32 End = Span.Offset + Span.Size;
	Object.Data.InsertUninitialized(End, Added);
	FMemory::Memcpy(Object.Data.GetData() + Span.SizeOffset, &Size, 4);
	FMemory::Memcpy(Object.Data.GetData() + Span.Offset, &NewCount, 4);
	FMemory::Memcpy(Object.Data.GetData() + Span.Offset + 4, Expanded.GetData(), Size - 4);
	for (FRelocation& Fixup : Object.Relocations)
	{
		if (Fixup.Offset >= End)
		{
			Fixup.Offset += Added;
		}
	}
	Object.ScriptEnd += Added;
	Growth += Added;
	return true;
}
} // namespace

bool RemapMaterials(const FPortablePackage& Package, FPortableExport& Object, TConstArrayView<TArray<int32>> Sections)
{
	TArray<FPropertySpan> Fields;
	PropertyValidation::FTagReader Reader(Package, Object);
	if (!Reader.Root(Fields))
	{
		return false;
	}
	for (const FPropertySpan& Field : Fields)
	{
		if (Field.Number || Field.bSkipped || !Field.Name.Equals(TEXT("LODInfo"), ESearchCase::IgnoreCase))
		{
			continue;
		}
		TArray<FPropertySpan> Overrides;
		if (!Reader.LodMaterialMaps(Field, Sections.Num(), Overrides))
		{
			return false;
		}
		int32 Growth = 0;
		for (int32 Lod = Overrides.Num() - 1; Lod >= 0; --Lod)
		{
			if (!ExpandOverrides(Object, Overrides[Lod], Sections[Lod], Growth))
			{
				return false;
			}
		}
		// The outer tag length includes the expanded per-platform fields.
		// Preserve that distinction from the portable byte count.
		uint8* Location = Object.Data.GetData() + Field.SizeOffset;
		const int32 Old = FPlatformMemory::ReadUnaligned<int32>(Location);
		if (Old > MaxSectionSize - Growth)
		{
			return false;
		}
		const int32 Size = Old + Growth;
		FMemory::Memcpy(Location, &Size, 4);
		break;
	}
	return true;
}
} // namespace SkeletalMeshIR

bool InspectProperties(const FPortablePackage& Package, const FPortableExport& Object, TArray<FPropertySpan>& Out,
                       FString& Error, FSurfaceBinding* Binding)
{
	Out.Reset();
	if (Binding)
	{
		*Binding = {};
	}
	PropertyValidation::FTagReader Reader(Package, Object);
	const auto Kind = RigValidation::Identify(Package, Object);
	if (Kind != RigValidation::ERecord::None)
	{
		return RigValidation::Inspect(
		    Package, Object, Kind, [&](int32 Start, int32 End) { return Reader.Region(Start, End); }, Error);
	}
	if (!Reader.Root(Out) || !Reader.NativeTags(Object, Out))
	{
		Error = FString::Printf(TEXT("Malformed tagged property, size or fixup at export byte %d."), Reader.Tell());
		return false;
	}
	if (Binding)
	{
		*Binding = Reader.SurfaceBinding;
	}
	return true;
}
} // namespace ModContent
