// Copyright (c) 2026 Nelaric Contributors
/** @file ModPropertyValidator.cpp
 * @brief Binds checked property values to the resource decoder chosen by UE.
 */
#include "ModPropertyValidator.h"

#include "Animation/ModAnimationValidation.h"
#include "Audio/ModAudioFormat.h"
#include "Font/ModFontFaceFormat.h"
#include "Material/ModSurfaceProgram.h"
#include "ModStaticMeshFormat.h"
#include "Niagara/ModVectorFieldFormat.h"
#include "Physics/ModPhysicsFormat.h"
#include "Serialization/MemoryReader.h"
#include "SkeletalMesh/ModSkeletalMeshFormat.h"
#include "Texture/ModMediaValidation.h"
#include "Texture/ModTextureFormat.h"
#include "UObject/FrameworkObjectVersion.h"
#include "UObject/ObjectMacros.h"

namespace ModContent
{
namespace PropertyValidation
{
bool ReadAudioProperties(const FPortablePackage& Package, const FPortableExport& Object,
                         TConstArrayView<FPropertySpan> Spans, Sound::FWaveProperties& Values)
{
	for (const FPropertySpan& Span : Spans)
	{
		if (Span.Number || Span.bSkipped)
		{
			continue;
		}
		if (Span.Name == TEXT("NumChannels") || Span.Name == TEXT("SampleRate"))
		{
			if (Span.Type != TEXT("IntProperty") || Span.Size != 4 || Span.ArrayIndex || !Span.Relocations.IsEmpty())
			{
				return false;
			}
			int32& Out = Span.Name == TEXT("NumChannels") ? Values.NumChannels : Values.SampleRate;
			Out = FPlatformMemory::ReadUnaligned<int32>(Object.Data.GetData() + Span.Offset);
		}
		else if (Span.Name == TEXT("LoadingBehavior") || Span.Name == TEXT("SampleRateQuality"))
		{
			if (Span.Type != TEXT("EnumProperty") || Span.Size != 8 || Span.ArrayIndex || Span.Relocations.Num() != 1 ||
			    Span.Relocations[0].Kind != ERelocation::Name || Span.Relocations[0].Number)
			{
				return false;
			}
			FString& Out = Span.Name == TEXT("LoadingBehavior") ? Values.LoadingBehavior : Values.SampleRateQuality;
			Out = Package.Names[Span.Relocations[0].Index];
		}
	}
	return true;
}

FStringView AudioChannelName(const FPortablePackage& Package, const FPropertySpan& Span)
{
	const FStringView ChannelType =
	    Span.Name == TEXT("AudioBusChannels") ? TEXT("EAudioBusChannels") : TEXT("ESourceBusChannels");
	if (Span.Type != TEXT("EnumProperty") || Span.Parameter != ChannelType || Span.Size != 8 || Span.ArrayIndex ||
	    Span.Relocations.Num() != 1 || Span.Relocations[0].Kind != ERelocation::Name || Span.Relocations[0].Number)
	{
		return {};
	}
	return Package.Names[Span.Relocations[0].Index];
}

bool CheckAudioBus(const FPortablePackage& Package, TConstArrayView<FPropertySpan> Spans)
{
	for (const FPropertySpan& Span : Spans)
	{
		if (!Span.Number && !Span.bSkipped && Span.Name == TEXT("AudioBusChannels"))
		{
			const FStringView Channels = AudioChannelName(Package, Span);
			return Channels == TEXT("EAudioBusChannels::Mono") || Channels == TEXT("EAudioBusChannels::Stereo") ||
			       Channels == TEXT("EAudioBusChannels::Quad") || Channels == TEXT("EAudioBusChannels::FivePointOne") ||
			       Channels == TEXT("EAudioBusChannels::SevenPointOne");
		}
	}
	return true;
}

bool IsEngineObject(const FPortablePackage& Package, int32 Ref, const TCHAR* ClassName)
{
	if (Ref < 0)
	{
		const FPortableImport& Import = Package.Imports[-Ref - 1];
		return Import.ClassPackage == TEXT("/Script/Engine") && Import.ClassName == ClassName;
	}
	if (!Ref || Package.Exports[Ref - 1].Class >= 0)
	{
		return false;
	}
	const FPortableImport& Type = Package.Imports[-Package.Exports[Ref - 1].Class - 1];
	return Type.ObjectName == ClassName && Package.Imports[-Type.Outer - 1].ObjectName == TEXT("/Script/Engine");
}

bool CheckBusReference(const FPortablePackage& Package, const FPropertySpan& Span)
{
	if (Span.Type != TEXT("ObjectProperty") || Span.Size != 4 || Span.ArrayIndex)
	{
		return false;
	}
	if (Span.Relocations.IsEmpty())
	{
		return true;
	}
	if (Span.Relocations.Num() != 1 || Span.Relocations[0].Kind != ERelocation::Object)
	{
		return false;
	}
	return IsEngineObject(Package, Span.Relocations[0].Index, TEXT("AudioBus"));
}

bool CheckSourceBus(const FPortablePackage& Package, const FPortableExport& Object,
                    TConstArrayView<FPropertySpan> Spans, const FResourceSlot& Slot)
{
	// Native initialization defaults to mono. A different archetype might
	// also change the loading mode without emitting a property tag.
	if (Object.Class >= 0 || Object.Template >= 0 || Object.Super ||
	    !Package.CustomVersions.ContainsByPredicate(
	        [](const FPortableVersion& Version)
	        {
		        return Version.Key == FFrameworkObjectVersion::GUID &&
		               Version.Version >= FFrameworkObjectVersion::RemoveSoundWaveCompressionName;
	        }))
	{
		return false;
	}
	const FPortableImport& Type = Package.Imports[-Object.Class - 1];
	const FPortableImport& Defaults = Package.Imports[-Object.Template - 1];
	if (Defaults.Outer != Type.Outer || Defaults.ClassPackage != TEXT("/Script/Engine") ||
	    Defaults.ClassName != TEXT("SoundSourceBus") || Defaults.ObjectName != TEXT("Default__SoundSourceBus"))
	{
		return false;
	}
	Sound::FSourceBusHeader Bus;
	Sound::FWaveProperties Values;
	Values.NumChannels = 1;
	if (!Bus.Read(Slot) || !ReadAudioProperties(Package, Object, Spans, Values) || !Values.MatchesLoadingMode(0) ||
	    Values.RateIndex() == INDEX_NONE ||
	    (Values.SampleRate != 0 && (Values.SampleRate < 1000 || Values.SampleRate > 384000)))
	{
		return false;
	}
	int32 Channels = 1;
	for (const FPropertySpan& Span : Spans)
	{
		if (Span.Number || Span.bSkipped)
		{
			continue;
		}
		if (Span.Name == TEXT("SourceBusChannels"))
		{
			const FStringView Mode = AudioChannelName(Package, Span);
			if (Mode == TEXT("ESourceBusChannels::Stereo"))
			{
				Channels = 2;
			}
			else if (Mode != TEXT("ESourceBusChannels::Mono"))
			{
				return false;
			}
		}
		else if (Span.Name == TEXT("SourceBusDuration"))
		{
			if (Span.Type != TEXT("FloatProperty") || Span.Size != 4 || Span.ArrayIndex || !Span.Relocations.IsEmpty())
			{
				return false;
			}
			const float Duration = FPlatformMemory::ReadUnaligned<float>(Object.Data.GetData() + Span.Offset);
			if (!FMath::IsFinite(Duration) || Duration < 0)
			{
				return false;
			}
		}
		else if ((Span.Name == TEXT("AudioBus") && !CheckBusReference(Package, Span)) ||
		         (Span.Name == TEXT("LoadingBehavior") && Span.Parameter != TEXT("ESoundWaveLoadingBehavior")))
		{
			return false;
		}
	}
	return Values.NumChannels == Channels;
}

bool CheckCollisionTail(const FPortableExport& Object, TConstArrayView<FPropertySpan> Spans, int32 MarkerIndex)
{
	bool bCollision = false;
	for (const FPropertySpan& Span : Spans)
	{
		if (!Span.Number && !Span.bSkipped && Span.Name == TEXT("bEnablePerPolyCollision"))
		{
			if (Span.Type != TEXT("BoolProperty") || Span.ArrayIndex)
			{
				return false;
			}
			bCollision = Span.bBoolValue;
		}
	}

	// The legacy object count must remain empty after applying every fixup.
	// Only the optional collision object may follow it.
	const int32 Start = Object.Relocations[MarkerIndex].Offset + 1;
	if (Object.Data.Num() - Start != (bCollision ? 8 : 4) || !FMemory::MemIsZero(Object.Data.GetData() + Start, 4))
	{
		return false;
	}
	const int32 Remaining = Object.Relocations.Num() - MarkerIndex - 1;
	if (!Remaining)
	{
		return !bCollision || FMemory::MemIsZero(Object.Data.GetData() + Start + 4, 4);
	}
	const FRelocation& Last = Object.Relocations.Last();
	return bCollision && Remaining == 1 && Last.Kind == ERelocation::Object && Last.Offset == Start + 4;
}

bool CheckCollisionMode(const FPortablePackage& Package, const FResourceSlot& Slot,
                        TConstArrayView<FPropertySpan> Spans)
{
	if (Slot.Input[0] != static_cast<uint8>(Collision::EShape::Body))
	{
		return true;
	}
	if (Slot.Input.Num() < 2 || Slot.Input[1] > 31)
	{
		return false;
	}
	constexpr const TCHAR* Modes[] = {TEXT("CTF_UseDefault"), TEXT("CTF_UseSimpleAndComplex"),
	                                  TEXT("CTF_UseSimpleAsComplex"), TEXT("CTF_UseComplexAsSimple")};
	const uint8 Mode = Slot.Input[1] >> 3;
	for (const FPropertySpan& Span : Spans)
	{
		if (Span.Number || Span.bSkipped || Span.Name != TEXT("CollisionTraceFlag"))
		{
			continue;
		}
		if ((Span.Type != TEXT("ByteProperty") && Span.Type != TEXT("EnumProperty")) || Span.ArrayIndex ||
		    Span.Size != 8 || Span.Relocations.Num() != 1 || Span.Relocations[0].Kind != ERelocation::Name ||
		    Span.Relocations[0].Number)
		{
			return false;
		}
		const FString& Name = Package.Names[Span.Relocations[0].Index];
		return Name == Modes[Mode] || Name == FString(TEXT("ECollisionTraceFlag::")) + Modes[Mode];
	}
	return Mode == 0;
}

// A byte backed by a texture group and a scoped enum both serialize
// their enumerator as one FName in a tagged property stream.
FStringView EnumValue(const FPortablePackage& Package, const FPropertySpan& Span, FStringView Type, FStringView Enum)
{
	if (Span.Type != Type || Span.Parameter != Enum || Span.ArrayIndex || Span.Size != 8 ||
	    Span.Relocations.Num() != 1 || Span.Relocations[0].Kind != ERelocation::Name || Span.Relocations[0].Number)
	{
		return {};
	}
	return Package.Names[Span.Relocations[0].Index];
}

bool CheckVectorField(const FPortableExport& Object, TConstArrayView<FPropertySpan> Spans, const FResourceSlot& Slot)
{
	VectorField::FGrid Grid;
	TConstArrayView<uint8> Samples;
	if (!VectorField::Read(Slot, Grid, Samples))
	{
		return false;
	}

	FIntVector Size = FIntVector::ZeroValue;
	bool bCPU = false;
	bool bBounds = false;
	for (const FPropertySpan& Span : Spans)
	{
		if (Span.Number || Span.bSkipped)
		{
			continue;
		}
		const uint8* Data = Object.Data.GetData() + Span.Offset;
		const FStringView Key = Span.Name;
		if (Key.Equals(TEXT("SizeX"), ESearchCase::IgnoreCase) || Key.Equals(TEXT("SizeY"), ESearchCase::IgnoreCase) ||
		    Key.Equals(TEXT("SizeZ"), ESearchCase::IgnoreCase))
		{
			if (Span.Type != TEXT("IntProperty") || Span.ArrayIndex || Span.Size != 4 || !Span.Relocations.IsEmpty())
			{
				return false;
			}
			const int32 Axis = FChar::ToUpper(Key[4]) - TEXT('X');
			Size[Axis] = FPlatformMemory::ReadUnaligned<int32>(Data);
		}
		else if (Key.Equals(TEXT("bAllowCPUAccess"), ESearchCase::IgnoreCase))
		{
			if (Span.Type != TEXT("BoolProperty") || Span.ArrayIndex || Span.Size || !Span.Relocations.IsEmpty())
			{
				return false;
			}
			bCPU = Span.bBoolValue;
		}
		else if (Key.Equals(TEXT("Intensity"), ESearchCase::IgnoreCase))
		{
			if (Span.Type != TEXT("FloatProperty") || Span.ArrayIndex || Span.Size != 4 ||
			    !Span.Relocations.IsEmpty() || !FMath::IsFinite(FPlatformMemory::ReadUnaligned<float>(Data)))
			{
				return false;
			}
		}
		else if (Key.Equals(TEXT("Bounds"), ESearchCase::IgnoreCase))
		{
			// Native FBox stores two double-precision vectors and a validity byte.
			if (Span.Type != TEXT("StructProperty") || Span.Parameter != TEXT("Box") || Span.ArrayIndex ||
			    Span.Size != 49 || !Span.Relocations.IsEmpty() || Data[48] != 1)
			{
				return false;
			}
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				const double Min = FPlatformMemory::ReadUnaligned<double>(Data + Axis * 8);
				const double Max = FPlatformMemory::ReadUnaligned<double>(Data + (Axis + 3) * 8);
				if (!FMath::IsFinite(Min) || !FMath::IsFinite(Max) || Min > Max || !FMath::IsFinite(Max - Min))
				{
					return false;
				}
			}
			bBounds = true;
		}
	}
	if (!bBounds || Size != Grid.Size || bCPU != (Grid.CPUAccess != 0))
	{
		return false;
	}
	// Reject non-finite half floats without converting or expanding the grid.
	for (int32 Index = 0; Index < Samples.Num(); Index += 2)
	{
		if ((FPlatformMemory::ReadUnaligned<uint16>(Samples.GetData() + Index) & 0x7c00) == 0x7c00)
		{
			return false;
		}
	}
	return true;
}

bool CheckFontPolicy(const FPortablePackage& Package, const FPortableExport& Object,
                     TConstArrayView<FPropertySpan> Spans)
{
	// ValidateSlots has checked the inline data or the final resource marker.
	FStringView Expected = TEXT("EFontLoadingPolicy::Inline");
	if (!Object.Relocations.IsEmpty())
	{
		const FRelocation& Last = Object.Relocations.Last();
		if (Last.Kind == ERelocation::Resource && Last.Offset >= Object.ScriptEnd)
		{
			const auto Policy = static_cast<FontFace::EPolicy>(Package.Resources[Last.Index].Input[0]);
			Expected = Policy == FontFace::EPolicy::Stream ? TEXT("EFontLoadingPolicy::Stream")
			                                               : TEXT("EFontLoadingPolicy::LazyLoad");
		}
	}
	// A delta stream can omit the native default, LazyLoad.
	FStringView Mode = TEXT("EFontLoadingPolicy::LazyLoad");
	for (const FPropertySpan& Span : Spans)
	{
		if (!Span.Number && !Span.bSkipped && Span.Name.Equals(TEXT("LoadingPolicy"), ESearchCase::IgnoreCase))
		{
			Mode = EnumValue(Package, Span, TEXT("EnumProperty"), TEXT("EFontLoadingPolicy"));
		}
	}
	return Mode == Expected;
}

bool AllowsMipStreaming(const FPortablePackage& Package, const FPropertySpan& Span)
{
	if (Span.Name.Equals(TEXT("NeverStream"), ESearchCase::IgnoreCase))
	{
		return Span.Type == TEXT("BoolProperty") && !Span.ArrayIndex && !Span.bBoolValue;
	}
	if (Span.Name.Equals(TEXT("LODGroup"), ESearchCase::IgnoreCase))
	{
		const FStringView Group = EnumValue(Package, Span, TEXT("ByteProperty"), TEXT("TextureGroup"));
		return Group.StartsWith(TEXT("TEXTUREGROUP_")) &&
		       !Group.Equals(TEXT("TEXTUREGROUP_UI"), ESearchCase::IgnoreCase) &&
		       !Group.Equals(TEXT("TEXTUREGROUP_MAX"), ESearchCase::IgnoreCase);
	}
	if (Span.Name.Equals(TEXT("MipLoadOptions"), ESearchCase::IgnoreCase))
	{
		const FStringView Mode = EnumValue(Package, Span, TEXT("EnumProperty"), TEXT("ETextureMipLoadOptions"));
		return Mode == TEXT("ETextureMipLoadOptions::Default") || Mode == TEXT("ETextureMipLoadOptions::AllMips");
	}
	return true;
}

// InspectProperties has already checked the object array, including
// null slots. A repeated reference occupies a separate row in the atlas.
bool CheckGradientRows(const FPortablePackage& Package, const FPortableExport& Object, const FPropertySpan& Span,
                       int32 Height)
{
	if (Span.Type != TEXT("ArrayProperty") || Span.Parameter != TEXT("ObjectProperty") || Span.ArrayIndex ||
	    Span.Size < 4)
	{
		return false;
	}
	const int32 Count = FPlatformMemory::ReadUnaligned<int32>(Object.Data.GetData() + Span.Offset);
	if (Count < 0 || Count > Height || Span.Size != 4 + Count * 4)
	{
		return false;
	}
	for (const auto& Entry : Span.Relocations)
	{
		if (Entry.Kind != ERelocation::Object || !IsEngineObject(Package, Entry.Index, TEXT("CurveLinearColor")))
		{
			return false;
		}
	}
	return true;
}

bool CheckLookup(const FPortablePackage& Package, const FPortableExport& Object, TConstArrayView<FPropertySpan> Spans,
                 const Texture::FDescription& Desc, TConstArrayView<uint8> Pixels, bool bAtlas)
{
	const bool bHalf = Desc.Format == Texture::RGBA16FFormat;
	const int32 Component = bHalf ? 2 : 4;
	if (Desc.Shape != Texture::EShape::Plane || Desc.TileSize || Desc.Levels != 1 ||
	    Desc.Usage != Texture::EUsage::Raw || Desc.Gamma != uint8(EGammaSpace::Linear) ||
	    (!bHalf && Desc.Format != Texture::RGBA32FFormat) ||
	    int64(Desc.Width) * Desc.Height * 4 * Component != Pixels.Num())
	{
		return false;
	}
	// Native class defaults apply when a property is absent from a delta save.
	uint32 Width = 256, Height = 256;
	bool bSquare = true;
	bool bSRGB = !bAtlas;
	for (const FPropertySpan& Span : Spans)
	{
		if (Span.Number || Span.bSkipped)
		{
			continue;
		}
		const auto Is = [&Span](FStringView Name) { return Span.Name.Equals(Name, ESearchCase::IgnoreCase); };
		const uint8* Data = Object.Data.GetData() + Span.Offset;
		if (Is(TEXT("SRGB")) || (bAtlas && Is(TEXT("bSquareResolution"))))
		{
			if (Span.Type != TEXT("BoolProperty") || Span.ArrayIndex || Span.Size || !Span.Relocations.IsEmpty())
			{
				return false;
			}
			(Is(TEXT("SRGB")) ? bSRGB : bSquare) = Span.bBoolValue;
		}
		else if (bAtlas && (Is(TEXT("TextureSize")) || Is(TEXT("TextureHeight"))))
		{
			if (Span.Type != TEXT("UInt32Property") || Span.ArrayIndex || Span.Size != 4 || !Span.Relocations.IsEmpty())
			{
				return false;
			}
			(Is(TEXT("TextureSize")) ? Width : Height) = FPlatformMemory::ReadUnaligned<uint32>(Data);
		}
		else if (bAtlas && Is(TEXT("GradientCurves")) && !CheckGradientRows(Package, Object, Span, Desc.Height))
		{
			return false;
		}
		else if (!bAtlas && (Is(TEXT("Brightness")) || Is(TEXT("TextureMultiplier"))))
		{
			if (Span.Type != TEXT("FloatProperty") || Span.ArrayIndex || Span.Size != 4 || !Span.Relocations.IsEmpty())
			{
				return false;
			}
			// Nonpositive brightness is valid for a mask-only IES profile.
			const float Value = FPlatformMemory::ReadUnaligned<float>(Data);
			if (!FMath::IsFinite(Value) || (Is(TEXT("TextureMultiplier")) && Value < 0))
			{
				return false;
			}
		}
	}
	if (bSRGB ||
	    (bAtlas && (Width != uint32(Desc.Width) || Height != uint32(Desc.Height) || (bSquare && Width != Height))))
	{
		return false;
	}
	// Negative curve samples are valid. Reject infinities and NaNs in
	// all four channels without expanding the pixel buffer.
	for (int32 Index = 0; Index < Pixels.Num(); Index += Component)
	{
		const uint8* Data = Pixels.GetData() + Index;
		if (bHalf ? (FPlatformMemory::ReadUnaligned<uint16>(Data) & 0x7c00) == 0x7c00
		          : !FMath::IsFinite(FPlatformMemory::ReadUnaligned<float>(Data)))
		{
			return false;
		}
	}
	return true;
}

bool CheckTextureProperties(const FPortablePackage& Package, const FPortableExport& Object, const FResourceSlot& Slot,
                            TConstArrayView<FPropertySpan> Spans)
{
	FMemoryReader Reader(Slot.Input, true);
	Texture::FDescription Description;
	Description.Serialize(Reader);
	if (Reader.IsError() || Object.Class >= 0)
	{
		return false;
	}
	const auto& Class = Package.Imports[-Object.Class - 1];
	const bool bAtlas = Class.ObjectName == Texture::CurveAtlasClass;
	const bool bLookup = bAtlas || Class.ObjectName == Texture::LightProfileClass;
	const bool bStreamable = Description.bStreamable;
	const bool bHighQuality = Description.bHighQuality;
	if (bStreamable || bLookup)
	{
		// Delta properties can omit fields set by the native archetype.
		// ValidateSlots already matched the texture class to its shape.
		if (Object.Template >= 0)
		{
			return false;
		}
		const FPortableImport& Defaults = Package.Imports[-Object.Template - 1];
		if (Defaults.Outer != Class.Outer || Defaults.ClassPackage != TEXT("/Script/Engine") ||
		    Defaults.ClassName != Class.ObjectName ||
		    Defaults.ObjectName != FString(TEXT("Default__")) + Class.ObjectName)
		{
			return false;
		}
	}
	if (bLookup && !CheckLookup(Package, Object, Spans, Description,
	                            MakeArrayView(Slot.Input).RightChop(int32(Reader.Tell())), bAtlas))
	{
		return false;
	}
	bool bVirtual = false;
	bool bHasHighQualitySetting = false;
	FStringView Group = TEXT("TEXTUREGROUP_World");
	int32 AssetBias = 0;
	bool bInheritLoad = true;
	for (const FPropertySpan& Span : Spans)
	{
		if (Span.Number || Span.bSkipped)
		{
			continue;
		}
		if (Description.Levels > 1)
		{
			if (Span.Name.Equals(TEXT("LODGroup"), ESearchCase::IgnoreCase))
			{
				Group = EnumValue(Package, Span, TEXT("ByteProperty"), TEXT("TextureGroup"));
			}
			else if (Span.Name.Equals(TEXT("LODBias"), ESearchCase::IgnoreCase))
			{
				if (Span.Type != TEXT("IntProperty") || Span.ArrayIndex || Span.Size != 4 ||
				    !Span.Relocations.IsEmpty())
				{
					return false;
				}
				AssetBias = FPlatformMemory::ReadUnaligned<int32>(Object.Data.GetData() + Span.Offset);
			}
			else if (Span.Name.Equals(TEXT("MipLoadOptions"), ESearchCase::IgnoreCase))
			{
				const FStringView Mode = EnumValue(Package, Span, TEXT("EnumProperty"), TEXT("ETextureMipLoadOptions"));
				bInheritLoad = Mode == TEXT("ETextureMipLoadOptions::Default");
				if (!bInheritLoad && Mode != TEXT("ETextureMipLoadOptions::OnlyFirstMip") &&
				    Mode != TEXT("ETextureMipLoadOptions::AllMips"))
				{
					return false;
				}
			}
		}
		if (Span.Name.Equals(TEXT("VirtualTextureStreaming"), ESearchCase::IgnoreCase))
		{
			if (Span.Type != TEXT("BoolProperty") || Span.ArrayIndex)
			{
				return false;
			}
			bVirtual = Span.bBoolValue;
		}
		else if (bHighQuality && Span.Name.Equals(TEXT("CompressionSettings"), ESearchCase::IgnoreCase))
		{
			const FStringView Setting =
			    EnumValue(Package, Span, TEXT("ByteProperty"), TEXT("TextureCompressionSettings"));
			if (Setting != TEXT("TC_BC7") && Setting != TEXT("TextureCompressionSettings::TC_BC7"))
			{
				return false;
			}
			bHasHighQualitySetting = true;
		}
		else if ((bLookup || bStreamable || bHighQuality) &&
		         Span.Name.Equals(TEXT("Availability"), ESearchCase::IgnoreCase))
		{
			if (EnumValue(Package, Span, TEXT("EnumProperty"), TEXT("ETextureAvailability")) !=
			    TEXT("ETextureAvailability::GPU"))
			{
				return false;
			}
		}
		else if (bStreamable && !AllowsMipStreaming(Package, Span))
		{
			return false;
		}
	}
	if (Description.Levels > 1 && (Group != FStringView(Description.Group) || Description.LodBias != AssetBias ||
	                               Description.bInheritLoad != bInheritLoad))
	{
		return false;
	}
	return bVirtual == (Description.TileSize != 0) && (!bHighQuality || bHasHighQualitySetting);
}

bool AllowsMeshStreaming(const FPortablePackage& Package, const FPortableExport& Object,
                         TConstArrayView<FPropertySpan> Spans, bool bSkeletal)
{
	// Omitted residency flags must inherit the native mesh defaults.
	if (Object.Class >= 0 || Object.Template >= 0 || Object.Super || Object.ScriptStart)
	{
		return false;
	}
	const FPortableImport& Defaults = Package.Imports[-Object.Template - 1];
	const TCHAR* MeshClass = bSkeletal ? TEXT("SkeletalMesh") : TEXT("StaticMesh");
	const TCHAR* DefaultName = bSkeletal ? TEXT("Default__SkeletalMesh") : TEXT("Default__StaticMesh");
	if (Defaults.Outer != Package.Imports[-Object.Class - 1].Outer || Defaults.ClassPackage != TEXT("/Script/Engine") ||
	    Defaults.ClassName != MeshClass || Defaults.ObjectName != DefaultName)
	{
		return false;
	}
	for (const FPropertySpan& Span : Spans)
	{
		if (Span.Number || Span.bSkipped)
		{
			continue;
		}
		// The resource is the sole runtime representation of editor
		// streaming settings.
		if (bSkeletal)
		{
			if (Span.Name.Equals(TEXT("LODSettings"), ESearchCase::IgnoreCase) ||
			    Span.Name.Equals(TEXT("bOverrideLODStreamingSettings"), ESearchCase::IgnoreCase) ||
			    Span.Name.Equals(TEXT("bSupportLODStreaming"), ESearchCase::IgnoreCase) ||
			    Span.Name.Equals(TEXT("MaxNumStreamedLODs"), ESearchCase::IgnoreCase) ||
			    Span.Name.Equals(TEXT("MaxNumOptionalLODs"), ESearchCase::IgnoreCase))
			{
				return false;
			}
		}
		else if (Span.Name.Equals(TEXT("LODGroup"), ESearchCase::IgnoreCase) ||
		         Span.Name.Equals(TEXT("NumStreamedLODs"), ESearchCase::IgnoreCase))
		{
			return false;
		}
		if (Span.Name.Equals(TEXT("NeverStream"), ESearchCase::IgnoreCase) ||
		    Span.Name.Equals(bSkeletal ? TEXT("bEnablePerPolyCollision") : TEXT("bAllowCPUAccess"),
		                     ESearchCase::IgnoreCase) ||
		    Span.Name.Equals(TEXT("bGlobalForceMipLevelsToBeResident"), ESearchCase::IgnoreCase))
		{
			if (Span.Type != TEXT("BoolProperty") || Span.ArrayIndex || Span.bBoolValue)
			{
				return false;
			}
		}
	}
	return true;
}

bool CheckNavigation(const FPortableExport& Object, TConstArrayView<FPropertySpan> Spans)
{
	// UE defaults to gathering convex geometry. A delta can instead
	// select primitive navigation shapes, or omit collision entirely.
	bool bGather = true;
	bool bPrimitives = false;
	for (const FPropertySpan& Span : Spans)
	{
		if (Span.Number || Span.bSkipped)
		{
			continue;
		}
		if (Span.Name == TEXT("bGatherConvexGeometry"))
		{
			if (Span.Type != TEXT("BoolProperty") || Span.ArrayIndex)
			{
				return false;
			}
			bGather = Span.bBoolValue;
		}
		else if (Span.Name == TEXT("CylinderCollision") || Span.Name == TEXT("BoxCollision"))
		{
			if (Span.Type != TEXT("ArrayProperty") || Span.ArrayIndex || Span.Size < 4)
			{
				return false;
			}
			bPrimitives |= FPlatformMemory::ReadUnaligned<int32>(Object.Data.GetData() + Span.Offset) != 0;
		}
	}
	const bool bHasFormats = bGather || bPrimitives;
	const int32 FormatBytes = bHasFormats ? ((Object.ObjectFlags & RF_ArchetypeObject) ? 4 : 1) : 0;
	// ValidateSlots consumed the GUID marker and the version-four prefix.
	const int32 GuidBytes = FPlatformMemory::ReadUnaligned<uint32>(Object.Data.GetData() + Object.ScriptEnd) ? 20 : 4;
	return Object.Data.Num() - Object.ScriptEnd == GuidBytes + 28 + FormatBytes + 4;
}

bool CheckBindings(const FPortablePackage& Package, const FPortableExport& Object, TConstArrayView<FPropertySpan> Spans,
                   FString& Error)
{
	if (Object.Class < 0 && !(Object.ObjectFlags & RF_ClassDefaultObject))
	{
		const auto& Class = Package.Imports[-Object.Class - 1];
		if (Class.ObjectName == FontFace::Kind && !(Object.ObjectFlags & RF_ArchetypeObject) &&
		    Package.Imports[-Class.Outer - 1].ObjectName == TEXT("/Script/Engine") &&
		    !CheckFontPolicy(Package, Object, Spans))
		{
			Error = TEXT("The font loading policy disagrees with its data.");
			return false;
		}
		if (Class.ObjectName == TEXT("AudioBus") &&
		    Package.Imports[-Class.Outer - 1].ObjectName == TEXT("/Script/Engine") && !CheckAudioBus(Package, Spans))
		{
			Error = TEXT("The audio bus channel layout is unsupported.");
			return false;
		}
		if (Class.ObjectName == TEXT("NavCollision") &&
		    Package.Imports[-Class.Outer - 1].ObjectName == TEXT("/Script/NavigationSystem") &&
		    !CheckNavigation(Object, Spans))
		{
			Error = TEXT("Navigation collision settings disagree with the resource marker.");
			return false;
		}
	}
	for (int32 I = 0; I < Object.Relocations.Num(); ++I)
	{
		const FRelocation& Fixup = Object.Relocations[I];
		if (Fixup.Kind != ERelocation::Resource)
		{
			continue;
		}
		const FResourceSlot& Slot = Package.Resources[Fixup.Index];
		if (Slot.Kind == VectorField::Kind && !CheckVectorField(Object, Spans, Slot))
		{
			Error = TEXT("Invalid vector field dimensions, bounds, CPU policy or volume samples.");
			return false;
		}
		if (Slot.Kind == TEXT("Physics") && !CheckCollisionMode(Package, Slot, Spans))
		{
			Error = TEXT("The body collision rule disagrees with its geometry.");
			return false;
		}
		if (Slot.Kind == TEXT("StaticMesh"))
		{
			FMemoryReader Source(Slot.Input, true);
			StaticMeshIR::FHeader Header;
			StaticMeshIR::FStreaming Streaming;
			if (!Header.Serialize(Source) || !Streaming.Serialize(Source, Header) ||
			    (Streaming.IsRequested() && !AllowsMeshStreaming(Package, Object, Spans, false)))
			{
				Error = TEXT("Static mesh properties disagree with LOD streaming settings.");
				return false;
			}
		}
		if (Slot.Kind == TEXT("Texture") && !CheckTextureProperties(Package, Object, Slot, Spans))
		{
			Error = TEXT("Invalid texture samples or properties for the selected image layout.");
			return false;
		}
		if (Slot.Kind == Sound::SourceBusKind && !CheckSourceBus(Package, Object, Spans, Slot))
		{
			Error = TEXT("Invalid sound source bus properties, identity or native loading mode.");
			return false;
		}
		if (Slot.Kind == TEXT("Audio"))
		{
			Sound::FWaveProperties Values;
			if (!ReadAudioProperties(Package, Object, Spans, Values))
			{
				Error = TEXT("Invalid SoundWave property type or index.");
				return false;
			}
			return Sound::ValidateAudioLayout(Slot, Values, Error);
		}
		if (Slot.Kind == TEXT("Animation"))
		{
			return AnimWire::ValidateAnimationLayout(Package, Object, Slot, Spans, Error);
		}
		if (Slot.Kind == TEXT("SkeletalMesh"))
		{
			FMemoryReader Source(Slot.Input, true);
			SkeletalMeshIR::FHeader Header;
			SkeletalMeshIR::FMeshPolicy Policy;
			if (!Header.Serialize(Source) || !Policy.Serialize(Source, Header) ||
			    (Policy.Streaming.IsRequested() && !AllowsMeshStreaming(Package, Object, Spans, true)))
			{
				Error = TEXT("Skeletal mesh properties require resident LODs.");
				return false;
			}
			if (!CheckCollisionTail(Object, Spans, I))
			{
				Error = TEXT("The skeletal mesh collision flag and object references disagree.");
				return false;
			}
		}
	}
	return true;
}

// Resolve after reading every package. A child may be serialized before
// the parent that owns its expression cache or share ancestors with siblings.
class FSurfaceParents
{
	struct FLink
	{
		FString Parent;
		FSurfaceBinding Binding;
		const FLink* Root = nullptr;
		int32 Depth = 0;

		bool Resolve(const FLink& Ancestor, FString& Error)
		{
			Root = Ancestor.Root ? Ancestor.Root : &Ancestor;
			Depth = Ancestor.Depth + 1;
			const FSurfaceBinding& Base = Root->Binding;
			const auto* Recipe = SurfaceIR::TextureSurface(Base.Recipe);
			if (!Recipe || !Base.Slot || (Binding.bOverrideShading && !Base.bHasLightingInputs) ||
			    (Binding.bOverrideClip && SurfaceIR::UsesOpacity(Recipe->Blend) && !Base.bHasBlendInputs) ||
			    (Binding.bOverrideTwoSided && Recipe->bUI))
			{
				return false;
			}

			// Disabled fields can still contain the editor's previous values.
			// Resolve each control independently, starting at the base.
			const FSurfaceBinding& Inherited = Ancestor.Binding;
			if (!Binding.bOverrideShading)
			{
				Binding.bLit = Inherited.bLit;
			}
			if (!Binding.bOverrideBlend)
			{
				Binding.Blend = Inherited.Blend;
			}
			if (!Binding.bOverrideClip)
			{
				Binding.Clip = Inherited.Clip;
			}
			if (!Binding.bOverrideTwoSided)
			{
				Binding.bTwoSided = Inherited.bTwoSided;
			}
			if (!Binding.Slot)
			{
				// UE uses a near comparison for the threshold when deciding
				// whether an instance needs a static permutation.
				return Binding.bLit == Inherited.bLit && Binding.Blend == Inherited.Blend &&
				       Binding.bTwoSided == Inherited.bTwoSided && FMath::IsNearlyEqual(Binding.Clip, Inherited.Clip);
			}

			// A new mask may add a default white input. A child never drops
			// graph data, so the cost remains bounded by its received size.
			FResourceSlot Expected;
			return Base.Slot->Input.Num() <= Binding.Slot->Input.Num() &&
			       SurfaceIR::BuildSurfaceInstance(*Base.Slot, Binding.Blend, Binding.bLit, Binding.bTwoSided,
			                                       Binding.Clip, Expected, Error) &&
			       Expected.Input == Binding.Slot->Input;
		}
	};

	TMap<FString, FLink> Links;

	// Object import classes and package ownership were checked by the load graph.
	static FString ParentPath(const FPortablePackage& Package, int32 Ref)
	{
		if (Ref > 0)
		{
			const auto& Parent = Package.Exports[Ref - 1];
			if (!Parent.Outer)
			{
				return (Package.PackageName + TEXT(".") + Parent.ObjectName).ToLower();
			}
		}
		else if (Ref < 0)
		{
			const auto& Parent = Package.Imports[-Ref - 1];
			if (Parent.Outer < 0)
			{
				const auto& Owner = Package.Imports[-Parent.Outer - 1];
				if (!Owner.Outer)
				{
					return (Owner.ObjectName + TEXT(".") + Parent.ObjectName).ToLower();
				}
			}
		}
		return {};
	}

public:
	bool Record(const FPortablePackage& Package, const FPortableExport& Object, const FSurfaceBinding& Binding)
	{
		if (!Binding.Parent && !Binding.Slot)
		{
			return true;
		}
		const bool bOverride = Binding.Parent && Binding.Slot;
		if (Object.Outer || Object.Super || Object.Template >= 0 || (Object.ObjectFlags & RF_ArchetypeObject))
		{
			return !bOverride;
		}
		FString Parent;
		if (Binding.Parent)
		{
			const auto& Defaults = Package.Imports[-Object.Template - 1];
			Parent = ParentPath(Package, Binding.Parent);
			if (Parent.IsEmpty() || Defaults.Outer != Package.Imports[-Object.Class - 1].Outer ||
			    Defaults.ClassPackage != TEXT("/Script/Engine") ||
			    Defaults.ClassName != TEXT("MaterialInstanceConstant") ||
			    Defaults.ObjectName != TEXT("Default__MaterialInstanceConstant"))
			{
				return !bOverride;
			}
		}
		Links.Add((Package.PackageName + TEXT(".") + Object.ObjectName).ToLower(), FLink{MoveTemp(Parent), Binding});
		return true;
	}

	bool Complete(FString& Error)
	{
		TArray<FLink*> Chain;
		for (auto& Pair : Links)
		{
			FLink& Child = Pair.Value;
			if (!Child.Binding.Slot || Child.Parent.IsEmpty() || Child.Root)
			{
				continue;
			}
			Chain.Reset();
			FLink* Link = &Child;
			// Count the cached suffix too. The same limit bounds cycles and
			// matches WritePermutation in the author SDK.
			while (Link && !Link->Root && !Link->Parent.IsEmpty())
			{
				if (Chain.Num() == MaxMaterialInstances)
				{
					Error = TEXT("Cyclic or excessive surface material inheritance on ") + Pair.Key;
					return false;
				}
				Chain.Add(Link);
				Link = Links.Find(Link->Parent);
			}
			if (!Link || Link->Depth + Chain.Num() > MaxMaterialInstances)
			{
				Error = TEXT("Missing, unsupported or excessive surface material inheritance on ") + Pair.Key;
				return false;
			}
			for (int32 Index = Chain.Num() - 1; Index >= 0; --Index)
			{
				FLink* Item = Chain[Index];
				if (!Item->Resolve(*Link, Error))
				{
					Error = TEXT("Invalid surface overrides, graph or bindings in the parent chain of ") + Pair.Key;
					return false;
				}
				Link = Item;
			}
		}
		return true;
	}
};
} // namespace PropertyValidation

bool ValidateProperties(const FPortableContent& Content, FString& Error)
{
	TArray<FPropertySpan> Spans;
	Texture::FMediaValidation Media(Content.PluginName);
	PropertyValidation::FSurfaceParents Surfaces;
	for (const FPortablePackage& Package : Content.Packages)
	{
		for (const FPortableExport& Object : Package.Exports)
		{
			FSurfaceBinding Binding;
			if (!InspectProperties(Package, Object, Spans, Error, &Binding) ||
			    !Media.Check(Package, Object, Spans, Error) ||
			    !PropertyValidation::CheckBindings(Package, Object, Spans, Error))
			{
				Error = Package.PackageName + TEXT(".") + Object.ObjectName + TEXT(": ") + Error;
				return false;
			}
			if (!Surfaces.Record(Package, Object, Binding))
			{
				Error = Package.PackageName + TEXT(".") + Object.ObjectName + TEXT(" has an invalid surface parent.");
				return false;
			}
		}
	}
	return Surfaces.Complete(Error);
}
} // namespace ModContent
