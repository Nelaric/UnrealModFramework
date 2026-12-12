// Copyright (c) 2026 Nelaric Contributors
/** @file ModPropertyValidator.cpp
 * @brief Binds checked property values to the resource decoder chosen by UE.
 */
#include "ModPropertyValidator.h"

#include "Animation/ModAnimationValidation.h"
#include "Audio/ModAudioFormat.h"
#include "Physics/ModPhysicsFormat.h"
#include "Serialization/MemoryReader.h"
#include "Texture/ModTextureFormat.h"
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

bool CheckVirtualTexture(const FResourceSlot& Slot, TConstArrayView<FPropertySpan> Spans)
{
	bool bVirtual = false;
	for (const FPropertySpan& Span : Spans)
	{
		if (!Span.Number && !Span.bSkipped && Span.Name == TEXT("VirtualTextureStreaming"))
		{
			if (Span.Type != TEXT("BoolProperty") || Span.ArrayIndex)
			{
				return false;
			}
			bVirtual = Span.bBoolValue;
		}
	}
	FMemoryReader Reader(Slot.Input, true);
	Texture::FDescription Description;
	Description.Serialize(Reader);
	return !Reader.IsError() && bVirtual == (Description.TileSize != 0);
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
		if (Slot.Kind == TEXT("Physics") && !CheckCollisionMode(Package, Slot, Spans))
		{
			Error = TEXT("The body collision rule disagrees with its geometry.");
			return false;
		}
		if (Slot.Kind == TEXT("Texture") && !CheckVirtualTexture(Slot, Spans))
		{
			Error = TEXT("Virtual texture streaming and the tile layout disagree.");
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
		if (Slot.Kind == TEXT("SkeletalMesh") && !CheckCollisionTail(Object, Spans, I))
		{
			Error = TEXT("The skeletal mesh collision flag and object references disagree.");
			return false;
		}
	}
	return true;
}
} // namespace PropertyValidation

bool ValidateProperties(const FPortableContent& Content, FString& Error)
{
	TArray<FPropertySpan> Spans;
	for (const FPortablePackage& Package : Content.Packages)
	{
		for (const FPortableExport& Object : Package.Exports)
		{
			if (!InspectProperties(Package, Object, Spans, Error) ||
			    !PropertyValidation::CheckBindings(Package, Object, Spans, Error))
			{
				Error = Package.PackageName + TEXT(".") + Object.ObjectName + TEXT(": ") + Error;
				return false;
			}
		}
	}
	return true;
}
} // namespace ModContent
