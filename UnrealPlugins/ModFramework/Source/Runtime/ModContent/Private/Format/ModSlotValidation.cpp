// Copyright (c) 2026 Nelaric Contributors
/** @file ModSlotValidation.cpp
 * @brief Checks where each platform resource enters its native export.
 * @details The resource builders decode payloads after this pass. No
 * object is deserialized while checking the surrounding byte protocol.
 */
#include "ModSlotValidation.h"

#include "Algo/BinarySearch.h"
#include "Audio/ModAudioFormat.h"
#include "Font/ModFontFaceFormat.h"
#include "Material/ModSurfaceProgram.h"
#include "Material/ModTextureSurfaces.h"
#include "ModContentValidation.h"
#include "ModPerPlatformProperty.h"
#include "ModStaticMeshFormat.h"
#include "Niagara/ModNiagaraProgram.h"
#include "Niagara/ModVectorFieldFormat.h"
#include "Physics/ModPhysicsFormat.h"
#include "Program/ModProgramData.h"
#include "Properties/ModPropertyValidator.h"
#include "Properties/ModRigValidation.h"
#include "Serialization/MemoryReader.h"
#include "SkeletalMesh/ModSkeletalMeshFormat.h"
#include "Texture/ModRenderTargetFormat.h"
#include "Texture/ModTextureFormat.h"
#include "UObject/ObjectMacros.h"

namespace ModContent::SlotValidation
{
using Program::FReader;
using Program::FSymbol;

bool Word(FReader& Reader, uint32 Expected)
{
	uint32 Actual;
	return Reader.Read(Actual) && Actual == Expected;
}

bool StripFlags(FReader& Reader)
{
	uint8 Global, Class;
	return Reader.Read(Global) && (Global == 1 || Global == 5) && Reader.Read(Class) && !Class;
}

bool ReadGuid(FReader& Reader, const FPortableExport& Object)
{
	uint32 HasGuid;
	if (!Reader.Read(HasGuid) || HasGuid > 1)
	{
		return false;
	}
	return !HasGuid || (Reader.Skip(16) && !FMemory::MemIsZero(Object.Data.GetData() + Reader.Tell() - 16, 16));
}

// A material and its texture can live in either package order. Keep only
// the binding class, never a second copy of the image or expression data.
class FSampleBindings
{
	enum class EType : uint8
	{
		Standard,
		StandardMasks,
		VirtualColor,
		VirtualNormal,
		VirtualMasks,
		Unsupported
	};

	struct FEntry
	{
		EType Type;
		bool bDefined;
		int32 AtlasHeight;
	};

	TMap<FString, FEntry> Local;

	bool Record(const FString& Path, EType Type, bool bDefinition, int32 AtlasHeight)
	{
		if (FEntry* Found = Local.Find(Path))
		{
			if (Type != Found->Type || AtlasHeight != Found->AtlasHeight || (bDefinition && Found->bDefined))
			{
				return false;
			}
			Found->bDefined |= bDefinition;
			return true;
		}
		if (Local.Num() >= Limits::MaxResources)
		{
			return false;
		}
		Local.Add(Path, FEntry{Type, bDefinition, AtlasHeight});
		return true;
	}

public:
	bool Define(const FPortablePackage& Package, const FPortableExport& Object, const Texture::FDescription& Desc,
	            bool bAtlas)
	{
		if (Object.Outer || Desc.Shape != Texture::EShape::Plane)
		{
			return true;
		}
		// Both ORM and independent opacity maps use linear mask data.
		// The SDK writes BGRA8 even when block compression is disabled.
		const bool bMasks = !bAtlas && Desc.Format == Texture::BGRA8Format &&
		                    Desc.Gamma == uint8(EGammaSpace::Linear) &&
		                    (Desc.Usage == Texture::EUsage::RGB || Desc.Usage == Texture::EUsage::RGBA ||
		                     Desc.Usage == Texture::EUsage::Raw);
		EType Type = Desc.Usage == Texture::EUsage::CPU ? EType::Unsupported
		             : bMasks                           ? EType::StandardMasks
		                                                : EType::Standard;
		if (Desc.TileSize && Type != EType::Unsupported)
		{
			// UE forces wrap for UDIMs. A single image must match the
			// compiled sampler's addressing on both axes.
			if (Desc.Blocks.Cells.IsEmpty() && (Desc.AddressX || Desc.AddressY))
			{
				Type = EType::Unsupported;
			}
			else if (Desc.Usage == Texture::EUsage::Normal)
			{
				Type = EType::VirtualNormal;
			}
			else
			{
				Type = bMasks                                     ? EType::VirtualMasks
				       : Desc.Gamma == uint8(EGammaSpace::Linear) ? EType::Unsupported
				                                                  : EType::VirtualColor;
			}
		}
		return Record((Package.PackageName + TEXT(".") + Object.ObjectName).ToLower(), Type, true,
		              bAtlas ? Desc.Height : 0);
	}

	bool Use(const SurfaceIR::FProgram& Surface)
	{
		constexpr EType Standard[] = {EType::Standard, EType::Standard, EType::StandardMasks, EType::StandardMasks,
		                              EType::Standard};
		constexpr EType Virtual[] = {EType::VirtualColor, EType::VirtualNormal, EType::VirtualMasks,
		                             EType::VirtualMasks, EType::VirtualColor};
		static_assert(UE_ARRAY_COUNT(Virtual) == SurfaceIR::TextureRoleCount &&
		              UE_ARRAY_COUNT(Standard) == SurfaceIR::TextureRoleCount);
		for (int32 Role = 0; Role < SurfaceIR::TextureRoleCount; ++Role)
		{
			for (int32 Option = 0; Option <= Surface.Routes[Role].Extras.Num(); ++Option)
			{
				const auto Binding = Surface.Texture(Role, Option);
				const EType Type = Binding.bVirtual ? Virtual[Role] : Standard[Role];
				const FString& Path = Binding.Path;
				if (Path.StartsWith(TEXT("/mod_")) && !Record(Path, Type, false, Binding.Atlas.Height))
				{
					return false;
				}
			}
		}
		return true;
	}

	bool Complete(FString& Error) const
	{
		for (const auto& Item : Local)
		{
			if (!Item.Value.bDefined)
			{
				Error = TEXT("Missing local surface texture ") + Item.Key;
				return false;
			}
		}
		return true;
	}
};

bool CheckTexture(const FPortablePackage& Package, const FPortableExport& Object, FReader& Reader,
                  Texture::EShape Shape, int32 Resource, bool bTemplate, FSampleBindings& Samples)
{
	if (!StripFlags(Reader) || !StripFlags(Reader) || !Word(Reader, 1) ||
	    (Shape == Texture::EShape::Plane && !Word(Reader, 1)))
	{
		return false;
	}
	if (bTemplate)
	{
		return Resource == INDEX_NONE;
	}
	if (Resource == INDEX_NONE)
	{
		return false;
	}
	const FResourceSlot& Slot = Package.Resources[Resource];
	if (Slot.Kind != TEXT("Texture") || !Slot.Dependencies.IsEmpty() || !Reader.Resource(Resource))
	{
		return false;
	}

	FSymbol End;
	if (!Reader.Name(End) || End.Number || Package.Names[End.Index] != TEXT("None"))
	{
		return false;
	}

	// The raw image protocol uses the ordinal and stride of the UE 5.6
	// ImageCore format. This core module has no dependency on ImageCore.
	constexpr int32 Strides[] = {1, 4, 4, 8, 8, 16, 2, 2, 4};
	FMemoryReader Source(Slot.Input, true);
	Texture::FDescription Description;
	Description.Serialize(Source);
	if (Source.IsError() || Description.Shape != Shape ||
	    !(Description.bStreamable ? Texture::IsStreamable(Description) : Description.HasValidDimensions()) ||
	    (Description.bHighQuality && !Texture::IsHighQualityColor(Description)) ||
	    Description.Format >= UE_ARRAY_COUNT(Strides) ||
	    Description.Gamma >= static_cast<uint8>(EGammaSpace::Invalid) || Description.Usage > Texture::EUsage::CPU)
	{
		return false;
	}
	int64 Remaining = Source.TotalSize() - Source.Tell();
	return Description.VisitMips(
	           [&](int32 Width, int32 Height, int32 Planes)
	           {
		           Remaining -= int64(Width) * Height * Planes * Strides[Description.Format];
		           return Remaining >= 0;
	           }) &&
	       Remaining == 0 &&
	       Samples.Define(Package, Object, Description,
	                      Package.Imports[-Object.Class - 1].ObjectName == Texture::CurveAtlasClass);
}

bool Materials(FReader& Reader, int32 Expected, bool bSkinned)
{
	int32 Count;
	if (!Reader.Read(Count) || Count != Expected)
	{
		return false;
	}
	for (int32 I = 0; I < Count; ++I)
	{
		int32 Material, Overlay;
		FSymbol Name;
		uint32 Initialized, Override;
		// Four density floats follow the two UE archive booleans. The
		// editor-only imported material slot name is never written.
		if (!Reader.Object(Material) || !Reader.Name(Name) || (bSkinned && !Word(Reader, 0)) ||
		    !Reader.Read(Initialized) || Initialized > 1 || !Reader.Read(Override) || Override > 1 ||
		    !Reader.Skip(16) || !Reader.Object(Overlay))
		{
			return false;
		}
	}
	return true;
}

// UStaticMesh consumes the wind block between render data and the
// material table. Only fixed-width literals are legal in this span.
bool CheckWind(FReader& Reader)
{
	uint32 Present;
	if (!Reader.Read(Present) || Present > 1)
	{
		return false;
	}
	if (!Present)
	{
		return true;
	}
	uint32 Bits;
	for (int32 I = 0; I < StaticMeshIR::WindParameterCount; ++I)
	{
		if (!Reader.Read(Bits) || !FMath::IsFinite(FPlatformMath::AsFloat(Bits)))
		{
			return false;
		}
	}
	for (int32 I = 0; I < StaticMeshIR::WindOptionCount; ++I)
	{
		if (!Reader.Read(Bits) || Bits > 1)
		{
			return false;
		}
	}
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		uint64 Component;
		if (!Reader.Read(Component))
		{
			return false;
		}
		const double Value = FPlatformMath::AsFloat(Component);
		// SpeedTree narrows the archive's FVector back to floats on load.
		if (!FMath::IsFinite(Value) || FMath::Abs(Value) > MAX_flt || double(float(Value)) != Value)
		{
			return false;
		}
	}
	if (!Reader.Read(Bits))
	{
		return false;
	}
	const float Length = FPlatformMath::AsFloat(Bits);
	return FMath::IsFinite(Length) && Length >= 0.f;
}

bool CheckStaticMesh(FReader& Reader, int32 Resource, const FResourceSlot& Slot)
{
	if (Slot.Kind != TEXT("StaticMesh") || !Slot.Dependencies.IsEmpty() || Slot.Input.IsEmpty() ||
	    Slot.Input.Num() > StaticMeshIR::MaxBytes)
	{
		return false;
	}
	FMemoryReader Source(Slot.Input, true);
	StaticMeshIR::FHeader Header;
	StaticMeshIR::FStreaming Streaming;
	int32 Body, Navigation, Count;
	if (!Header.Serialize(Source) || !Streaming.Serialize(Source, Header) || !StripFlags(Reader) || !Word(Reader, 1) ||
	    !Reader.Object(Body) || !Reader.Object(Navigation) || !Reader.Skip(16) || !Reader.Read(Count) || Count < 0 ||
	    Count > MAX_uint16)
	{
		return false;
	}
	for (int32 I = 0; I < Count; ++I)
	{
		int32 Socket;
		if (!Reader.Object(Socket))
		{
			return false;
		}
	}
	return Reader.Resource(Resource) && CheckWind(Reader) && Materials(Reader, Header.MaterialCount, false);
}

bool Skeleton(FReader& Reader, int32 TotalBones, const FPortablePackage& Package)
{
	// The slot includes virtual bones while the reference skeleton holds
	// the raw bones only. The pose array and name map use the raw count.
	int32 Count;
	if (!Reader.Read(Count) || Count <= 0 || Count > TotalBones)
	{
		return false;
	}
	TArray<uint64> Names;
	Names.Reserve(Count);
	for (int32 I = 0; I < Count; ++I)
	{
		FSymbol Name;
		int32 Parent;
		if (!Reader.Name(Name) || (!Name.Number && Package.Names[Name.Index] == TEXT("None")) || !Reader.Read(Parent) ||
		    (I ? Parent < 0 || Parent >= I : Parent != INDEX_NONE))
		{
			return false;
		}
		Names.Add(Name.Key());
	}
	// A serialized double-precision transform contains ten scalars without
	// the alignment padding used by the in-memory SIMD representation.
	if (!Word(Reader, Count) || !Reader.Skip(Count * 80) || !Word(Reader, Count))
	{
		return false;
	}
	TBitArray<> Seen(false, Count);
	for (int32 I = 0; I < Count; ++I)
	{
		FSymbol Name;
		int32 Index;
		if (!Reader.Name(Name) || !Reader.Read(Index) || !Names.IsValidIndex(Index) || Seen[Index] ||
		    Name.Key() != Names[Index])
		{
			return false;
		}
		Seen[Index] = true;
	}
	Names.Sort();
	for (int32 I = 1; I < Count; ++I)
	{
		if (Names[I] == Names[I - 1])
		{
			return false;
		}
	}
	return true;
}

bool CheckSkinnedMesh(const FPortablePackage& Package, FReader& Reader, int32 Resource, const FResourceSlot& Slot)
{
	if (Slot.Kind != TEXT("SkeletalMesh") || !Slot.Dependencies.IsEmpty() || Slot.Input.IsEmpty() ||
	    Slot.Input.Num() > SkeletalMeshIR::MaxBytes)
	{
		return false;
	}
	FMemoryReader Source(Slot.Input, true);
	SkeletalMeshIR::FHeader Header;
	SkeletalMeshIR::FMeshPolicy Policy;
	if (!Header.Serialize(Source) || !Policy.Serialize(Source, Header) || !StripFlags(Reader) || !Reader.Skip(56) ||
	    !Materials(Reader, Header.MaterialCount, true) || !Skeleton(Reader, Header.BoneCount, Package) ||
	    !Word(Reader, 1) || !Reader.Resource(Resource) || !Word(Reader, 0))
	{
		return false;
	}
	// Per-poly collision requires resident geometry.
	int32 Collision;
	return Reader.Peek() == INDEX_NONE || (!Policy.Streaming.IsRequested() && Reader.Object(Collision));
}

bool CollisionMarker(const FPortablePackage& Package, FReader& Reader, int32 Resource, Collision::EShape Shape)
{
	if (Resource == INDEX_NONE)
	{
		return false;
	}
	const FResourceSlot& Slot = Package.Resources[Resource];
	return Slot.Kind == TEXT("Physics") && Slot.Input.Num() > 1 && Slot.Input.Num() <= Collision::MaxGeometryBytes &&
	       Slot.Input[0] == static_cast<uint8>(Shape) && Reader.Resource(Resource);
}

bool BodySetup(const FPortablePackage& Package, FReader& Reader, int32 Resource)
{
	if (!Reader.Skip(16) || !Word(Reader, 1))
	{
		return false;
	}
	// The target's physics profile determines the cooked-data flag.
	// Analytic shapes need only the literal false and an empty format list.
	if (Resource == INDEX_NONE)
	{
		return Word(Reader, 0) && Word(Reader, 0);
	}
	return CollisionMarker(Package, Reader, Resource, Collision::EShape::Body);
}

bool Navigation(const FPortablePackage& Package, FReader& Reader, int32 Resource, bool bTemplate)
{
	if (!Word(Reader, 0xA237F237u) || !Word(Reader, 4) || !Reader.Skip(16) || !Word(Reader, 1))
	{
		return false;
	}
	if (Resource != INDEX_NONE)
	{
		if (bTemplate || !CollisionMarker(Package, Reader, Resource, Collision::EShape::Navigation))
		{
			return false;
		}
	}
	else if (bTemplate && Reader.Peek() == 0)
	{
		// A template with a convex payload has an empty format list. A null
		// area class alone has the same first word, so try the shorter form.
		FReader AreaOnly = Reader;
		int32 Area;
		if (AreaOnly.Object(Area) && AreaOnly.Peek() == INDEX_NONE)
		{
			Reader = AreaOnly;
			return true;
		}
		if (!Word(Reader, 0))
		{
			return false;
		}
	}
	int32 Area;
	return Reader.Object(Area);
}

bool TextureShape(const FString& Name, Texture::EShape& Out)
{
	if (Name == TEXT("Texture2D") || Name == Texture::LightProfileClass || Name == Texture::CurveAtlasClass)
	{
		Out = Texture::EShape::Plane;
	}
	else if (Name == TEXT("Texture2DArray"))
	{
		Out = Texture::EShape::Array;
	}
	else if (Name == TEXT("TextureCube"))
	{
		Out = Texture::EShape::Cube;
	}
	else if (Name == TEXT("TextureCubeArray"))
	{
		Out = Texture::EShape::CubeArray;
	}
	else if (Name == TEXT("VolumeTexture"))
	{
		Out = Texture::EShape::Volume;
	}
	else
	{
		return false;
	}
	return true;
}

namespace NiagaraSlots
{
const FPropertySpan* Field(TConstArrayView<FPropertySpan> Fields, FStringView Key)
{
	return Fields.FindByPredicate([Key](const FPropertySpan& Value)
	                              { return Value.Name == Key && !Value.Number && !Value.ArrayIndex; });
}

FStringView EnumValue(const FPortablePackage& Package, const FPropertySpan& Span)
{
	if (Span.Type != TEXT("EnumProperty") || Span.Size != 8 || Span.Relocations.Num() != 1 ||
	    Span.Relocations[0].Kind != ERelocation::Name || Span.Relocations[0].Number)
	{
		return {};
	}
	return Package.Names[Span.Relocations[0].Index];
}

// Struct values begin directly at the first tag. Supply the UObject
// control byte to reuse the same bounded parser for each nested field.
struct FStructView
{
	FPortableExport Data;
	TArray<FPropertySpan> Fields;

	bool Read(const FPortablePackage& Package, const FPortableExport& Owner, const FPropertySpan& Span)
	{
		if (Span.Type != TEXT("StructProperty") || Span.Size < 8 || Span.Size > 16 * 1024 * 1024)
		{
			return false;
		}
		Data.Data.Add(0);
		Data.Data.Append(Owner.Data.GetData() + Span.Offset, Span.Size);
		Data.ScriptEnd = Data.Data.Num();
		Data.Relocations.Append(Span.Relocations.GetData(), Span.Relocations.Num());
		for (auto& Fixup : Data.Relocations)
		{
			Fixup.Offset += 1 - Span.Offset;
		}
		FString Error;
		return InspectProperties(Package, Data, Fields, Error);
	}
};

bool MatchId(const FPortablePackage& Package, const FPortableExport& Object, const FPropertySpan& Id,
             const NiagaraIR::FProgram& Program)
{
	FStructView Compilation;
	if (!Compilation.Read(Package, Object, Id))
	{
		return false;
	}
	const auto* Compiler = Field(Compilation.Fields, TEXT("CompilerVersionID"));
	const auto* Base = Field(Compilation.Fields, TEXT("BaseScriptCompileHash"));
	if (!Compiler || Compiler->Type != TEXT("StructProperty") || Compiler->Size != 16 ||
	    !Compiler->Relocations.IsEmpty() ||
	    FMemory::Memcmp(Compilation.Data.Data.GetData() + Compiler->Offset, &Program.CompilerVersion, 16))
	{
		return false;
	}
	FStructView Hash;
	if (!Base || !Hash.Read(Package, Compilation.Data, *Base))
	{
		return false;
	}
	const auto* Bytes = Field(Hash.Fields, TEXT("DataHash"));
	if (!Bytes || Bytes->Type != TEXT("ArrayProperty") || Bytes->Size != 24 || !Bytes->Relocations.IsEmpty())
	{
		return false;
	}
	const uint8* Value = Hash.Data.Data.GetData() + Bytes->Offset;
	return FPlatformMemory::ReadUnaligned<int32>(Value) == 20 &&
	       !FMemory::Memcmp(Value + 4, Program.BaseHash.GetData(), 20);
}

bool MatchOwner(const FPortablePackage& Package, const FPortableExport& Object, const NiagaraIR::FImport& Import)
{
	const auto& Program = Import.Local;
	const FPortableExport* Current = &Object;
	FString Relative;
	while (Current->Outer > 0)
	{
		Relative = Relative.IsEmpty() ? Current->ObjectName : Current->ObjectName + TEXT(".") + Relative;
		if (Relative.Len() > Program.Script.Len())
		{
			return false;
		}
		Current = &Package.Exports[Current->Outer - 1];
	}
	if (Current->Outer || Current->Class >= 0 || !Current->bIsAsset ||
	    !Relative.Equals(Program.Script, ESearchCase::IgnoreCase) ||
	    !Program.Owner.EndsWith(TEXT(".") + Current->ObjectName) ||
	    Program.Owner != Package.PackageName + TEXT(".") + Current->ObjectName)
	{
		return false;
	}
	const FPortableImport& Class = Package.Imports[-Current->Class - 1];
	return Class.Outer < 0 && Class.ObjectName == TEXT("NiagaraSystem") &&
	       Package.Imports[-Class.Outer - 1].ObjectName == TEXT("/Script/Niagara");
}

bool Validate(const FPortablePackage& Package, const FPortableExport& Object, FReader& Reader, int32 Resource)
{
	TArray<FPropertySpan> Fields;
	FString Error;
	if (Object.ScriptStart || !InspectProperties(Package, Object, Fields, Error))
	{
		return false;
	}
	const FPropertySpan* Usage = Field(Fields, TEXT("Usage"));
	const FStringView Kind = Usage ? EnumValue(Package, *Usage) : FStringView();
	const bool bEmpty = Resource == INDEX_NONE && Reader.Peek() == INDEX_NONE;
	if (Usage && Kind.IsEmpty())
	{
		return false;
	}
	if (Kind != TEXT("ENiagaraScriptUsage::ParticleGPUComputeScript") && Kind != TEXT("ParticleGPUComputeScript"))
	{
		return bEmpty;
	}

	// Niagara can keep an uncompiled GPU script on a CPU emitter. UE
	// writes no resource count at all for that script.
	const auto* VM = Field(Fields, TEXT("CachedScriptVM"));
	if (!VM)
	{
		return bEmpty;
	}
	FStructView Compiled;
	if (!Compiled.Read(Package, Object, *VM))
	{
		return false;
	}
	const auto* Status = Field(Compiled.Fields, TEXT("LastCompileStatus"));
	if (!Status)
	{
		return bEmpty;
	}
	const FStringView State = EnumValue(Package, *Status);
	if (State == TEXT("ENiagaraScriptCompileStatus::NCS_Unknown") || State == TEXT("NCS_Unknown"))
	{
		return bEmpty;
	}
	if (State != TEXT("ENiagaraScriptCompileStatus::NCS_UpToDate") && State != TEXT("NCS_UpToDate") &&
	    State != TEXT("ENiagaraScriptCompileStatus::NCS_UpToDateWithWarnings") &&
	    State != TEXT("NCS_UpToDateWithWarnings") &&
	    State != TEXT("ENiagaraScriptCompileStatus::NCS_ComputeUpToDateWithWarnings") &&
	    State != TEXT("NCS_ComputeUpToDateWithWarnings"))
	{
		return false;
	}

	if (Resource == INDEX_NONE || !Reader.Resource(Resource) || Reader.Peek() != INDEX_NONE)
	{
		return false;
	}
	const auto* Id = Field(Fields, TEXT("CachedScriptVMId"));
	const FResourceSlot& Slot = Package.Resources[Resource];
	NiagaraIR::FImport Import;
	return Id && NiagaraIR::ReadImport(Slot, Import) && MatchOwner(Package, Object, Import) &&
	       MatchId(Package, Object, *Id, Import.Host);
}
} // namespace NiagaraSlots

bool ValidateNative(const FPortablePackage& Package, const FPortableExport& Object, int32 Resource,
                    FSampleBindings& Samples)
{
	if (Object.ObjectFlags & RF_ClassDefaultObject)
	{
		return Resource == INDEX_NONE && Object.ScriptStart == 0;
	}
	// Rig records have neither the UObject property terminator nor
	// its optional GUID. InspectProperties validates their full stream.
	if (RigValidation::Identify(Package, Object) != RigValidation::ERecord::None)
	{
		return Resource == INDEX_NONE && !Object.ScriptStart && !Object.ScriptEnd;
	}
	const int32 First = Algo::LowerBoundBy(Object.Relocations, Object.ScriptEnd, &FRelocation::Offset);
	FReader Reader(Object, Object.ScriptEnd, Object.Data.Num(), First);
	if (!ReadGuid(Reader, Object))
	{
		return false;
	}
	if (Object.Class >= 0)
	{
		return Resource == INDEX_NONE;
	}
	const FPortableImport& Type = Package.Imports[-Object.Class - 1];
	const FString& Module = Package.Imports[-Type.Outer - 1].ObjectName;
	const FString& Name = Type.ObjectName;
	const bool bTemplate = (Object.ObjectFlags & RF_ArchetypeObject) != 0;
	if (Module == TEXT("/Script/Niagara") && Name == TEXT("NiagaraScript"))
	{
		return NiagaraSlots::Validate(Package, Object, Reader, Resource);
	}
	if (Module == TEXT("/Script/NavigationSystem") && Name == TEXT("NavCollision"))
	{
		return Object.ScriptStart == 0 && Navigation(Package, Reader, Resource, bTemplate) &&
		       Reader.Peek() == INDEX_NONE;
	}
	if (Module != TEXT("/Script/Engine"))
	{
		return Resource == INDEX_NONE;
	}
	Texture::EShape Shape;
	if (Texture::RenderTargetShape(Name, Shape))
	{
		// Only UTexture's strip flags follow the optional UObject GUID.
		return Object.ScriptStart == 0 && Resource == INDEX_NONE && StripFlags(Reader) && Reader.Peek() == INDEX_NONE;
	}
	if (TextureShape(Name, Shape))
	{
		return Object.ScriptStart == 0 && CheckTexture(Package, Object, Reader, Shape, Resource, bTemplate, Samples) &&
		       Reader.Peek() == INDEX_NONE;
	}
	if (Name == TEXT("BodySetup") || Name == TEXT("SkeletalBodySetup"))
	{
		return Object.ScriptStart == 0 && BodySetup(Package, Reader, Resource) && Reader.Peek() == INDEX_NONE;
	}
	if (Name == TEXT("Material") || Name == TEXT("MaterialInstanceConstant"))
	{
		// A parameter-only instance reuses its parent shader map. A new
		// permutation belongs exclusively to the material slot builder.
		if (Resource == INDEX_NONE)
		{
			return Name == TEXT("MaterialInstanceConstant");
		}
		const FResourceSlot& Material = Package.Resources[Resource];
		const FRelocation& Marker = Object.Relocations.Last();
		if (!Material.Kind.Equals(TEXT("Material"), ESearchCase::CaseSensitive) || Material.Input.IsEmpty() ||
		    Material.Input.Num() > 1024 * 1024 || Marker.Kind != ERelocation::Resource || Marker.Index != Resource ||
		    Marker.Offset != Object.Data.Num() - 1 || Marker.Offset < Reader.Tell())
		{
			return false;
		}
		if (SurfaceIR::IsSurface(Material))
		{
			SurfaceIR::FProgram Surface;
			FString Error;
			if (bTemplate || Object.ScriptStart || !SurfaceIR::Decode(Material, Surface, Error) ||
			    Surface.bStaticInstance != (Name == TEXT("MaterialInstanceConstant")) || !Samples.Use(Surface))
			{
				return false;
			}
			if (Surface.bStaticInstance)
			{
				// Property validation checks the instance defaults and resolves
				// the parent that supplies the expression cache.
				return !Object.Outer;
			}
			if (SurfaceIR::UsesTint(Surface.Kind))
			{
				// Omitted tagged fields must inherit the engine material defaults.
				if (Object.Template >= 0 || Object.Super)
				{
					return false;
				}
				const FPortableImport& Defaults = Package.Imports[-Object.Template - 1];
				if (Defaults.Outer != Type.Outer || Defaults.ClassPackage != TEXT("/Script/Engine") ||
				    Defaults.ClassName != TEXT("Material") || Defaults.ObjectName != TEXT("Default__Material"))
				{
					return false;
				}
			}
			return true;
		}
		return Material.Dependencies.IsEmpty() && Material.Input[0] == (Name == TEXT("Material") ? 0 : 1);
	}
	if (Name == TEXT("SoundCue"))
	{
		return !Object.ScriptStart && Resource == INDEX_NONE && StripFlags(Reader) && Reader.Peek() == INDEX_NONE;
	}
	if (Name == TEXT("SoundMix") || Name == TEXT("SoundAttenuation") || Name == TEXT("AudioBus"))
	{
		return !Object.ScriptStart && Resource == INDEX_NONE && Reader.Peek() == INDEX_NONE;
	}
	if (Name == TEXT("SoundSourceBus"))
	{
		if (bTemplate || Object.ScriptStart != 0 || Resource == INDEX_NONE)
		{
			return false;
		}
		const FResourceSlot& Bus = Package.Resources[Resource];
		return Bus.Kind.Equals(Sound::SourceBusKind, ESearchCase::CaseSensitive) && Bus.Dependencies.IsEmpty() &&
		       Reader.Resource(Resource) && Reader.Peek() == INDEX_NONE;
	}
	if (Name == VectorField::Kind)
	{
		return !bTemplate && !Object.ScriptStart && Resource != INDEX_NONE &&
		       Package.Resources[Resource].Kind.Equals(VectorField::Kind, ESearchCase::CaseSensitive) &&
		       Reader.Resource(Resource) && Reader.Peek() == INDEX_NONE;
	}
	if (Name == FontFace::Kind && !bTemplate)
	{
		if (Object.ScriptStart != 0)
		{
			return false;
		}
		if (Resource != INDEX_NONE)
		{
			return Package.Resources[Resource].Kind.Equals(FontFace::Kind, ESearchCase::CaseSensitive) &&
			       Reader.Resource(Resource) && Reader.Peek() == INDEX_NONE;
		}
		// Only a complete inline face can omit the external data slot.
		uint32 Cooked = 0, Inline = 0;
		return Reader.Read(Cooked) && Cooked == 1 && Reader.Read(Inline) && Inline == 1 &&
		       Reader.NextFixup() == Object.Relocations.Num() &&
		       FontFace::ValidateData(MakeArrayView(Object.Data).RightChop(Reader.Tell()));
	}
	if (Resource == INDEX_NONE)
	{
		return Name != TEXT("StaticMesh") && Name != TEXT("AnimSequence") && Name != TEXT("SoundWave") &&
		       (Name != TEXT("SkeletalMesh") || bTemplate);
	}
	if (Object.ScriptStart != 0)
	{
		return false;
	}
	const FResourceSlot& Slot = Package.Resources[Resource];
	if (Name == TEXT("SoundWave"))
	{
		return Slot.Kind == TEXT("Audio") && Reader.Resource(Resource) && Reader.Peek() == INDEX_NONE;
	}
	if (Name == TEXT("AnimSequence"))
	{
		// The codec-specific validator consumes the complete native tail.
		return Slot.Kind == TEXT("Animation");
	}
	if (Name == TEXT("StaticMesh"))
	{
		return CheckStaticMesh(Reader, Resource, Slot) && Reader.Peek() == INDEX_NONE;
	}
	if (Name == TEXT("SkeletalMesh"))
	{
		return !bTemplate && CheckSkinnedMesh(Package, Reader, Resource, Slot) && Reader.Peek() == INDEX_NONE;
	}
	return false;
}

bool ValidateOwner(const FPortablePackage& Package, const FPortableExport& Object, FSampleBindings& Samples)
{
	int32 Native = INDEX_NONE;
	bool bHasTaggedTail = false;
	if (Object.Class < 0 && !(Object.ObjectFlags & RF_ClassDefaultObject))
	{
		const auto& Class = Package.Imports[-Object.Class - 1];
		const FString& Name = Class.ObjectName;
		bHasTaggedTail = Package.Imports[-Class.Outer - 1].ObjectName == TEXT("/Script/Engine") &&
		                 (Name == TEXT("DataTable") || Name == TEXT("CurveTable") || Name == TEXT("Material") ||
		                  Name == TEXT("MaterialInstanceConstant"));
	}
	for (const FRelocation& Fixup : Object.Relocations)
	{
		if (Fixup.Kind != ERelocation::Resource)
		{
			continue;
		}
		const FResourceSlot& Slot = Package.Resources[Fixup.Index];
		if (Slot.Kind == PerPlatform::Kind)
		{
			if (Fixup.Offset < Object.ScriptStart || (!bHasTaggedTail && Fixup.Offset >= Object.ScriptEnd) ||
			    !PerPlatform::NativeSize(Slot))
			{
				return false;
			}
		}
		else if (Fixup.Offset < Object.ScriptEnd || Native != INDEX_NONE)
		{
			return false;
		}
		else
		{
			Native = Fixup.Index;
		}
	}
	return ValidateNative(Package, Object, Native, Samples);
}
} // namespace ModContent::SlotValidation

namespace ModContent
{
bool ValidateSlots(const FPortableContent& Content, FString& Error)
{
	// A small description can request a large resident surface. Apply
	// the limit across all packages even before a device is selected.
	uint64 Remaining = MaxSectionSize;
	SlotValidation::FSampleBindings Samples;
	for (const FPortablePackage& Package : Content.Packages)
	{
		if (!Texture::ValidateRenderTargets(
		        Package, Remaining, [](const Texture::FRenderTarget&, FString&) { return true; }, Error))
		{
			return false;
		}
		for (const FPortableExport& Object : Package.Exports)
		{
			if (!SlotValidation::ValidateOwner(Package, Object, Samples))
			{
				if (Object.Class < 0 && Package.Imports[-Object.Class - 1].ObjectName == FontFace::Kind)
				{
					Error = TEXT("Missing or invalid font data in ") + Package.PackageName + TEXT(".") +
					        Object.ObjectName + TEXT(". Repackage the mod with an updated SDK.");
					return false;
				}
				Error = TEXT("Invalid portable resource owner, marker or native layout in ") + Package.PackageName +
				        TEXT(".") + Object.ObjectName;
				return false;
			}
		}
	}
	return Samples.Complete(Error) &&
	       FontFace::VisitFiles(Content, [](FString, TConstArrayView<uint8>) { return true; }, Error);
}
} // namespace ModContent
