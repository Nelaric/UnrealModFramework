// Copyright (c) 2026 Nelaric Contributors
/** @file ModMediaValidation.cpp
 * @brief Checks UE 5.6 dynamic media assets without opening a source.
 */
#include "Texture/ModMediaValidation.h"

#include "Texture/ModTextureFields.h"
#include "UObject/ObjectMacros.h"

namespace ModContent::Texture
{
namespace Media
{
constexpr TCHAR Module[] = TEXT("/Script/MediaAssets");
constexpr TCHAR Player[] = TEXT("MediaPlayer");
constexpr TCHAR Surface[] = TEXT("MediaTexture");

// Graph validation has resolved Mod imports and matched their exact
// class to the target export. A host object or a native default object
// cannot stand in for a player in this archive.
bool PlayerReference(const FPortablePackage& Package, const FPropertySpan& Span, const FString& Mount)
{
	if (Span.Type != TEXT("ObjectProperty") || Span.Size != 4)
	{
		return false;
	}
	if (Span.Relocations.IsEmpty())
	{
		// InspectProperties only accepts a null literal for an object.
		return true;
	}
	if (Span.Relocations.Num() != 1 || Span.Relocations[0].Kind != ERelocation::Object)
	{
		return false;
	}
	const int32 Ref = Span.Relocations[0].Index;
	if (Ref < 0)
	{
		const FPortableImport& Target = Package.Imports[-Ref - 1];
		return Target.ClassPackage == Module && Target.ClassName == Player && Target.Outer < 0 &&
		       Package.Imports[-Target.Outer - 1].ObjectName.StartsWith(Mount, ESearchCase::CaseSensitive);
	}
	const FPortableExport& Target = Package.Exports[Ref - 1];
	if (Target.Class >= 0)
	{
		return false;
	}
	const FPortableImport& Type = Package.Imports[-Target.Class - 1];
	return Type.ObjectName == Player && Package.Imports[-Type.Outer - 1].ObjectName == Module;
}

bool SurfaceField(const FPortablePackage& Package, const FPortableExport& Object, const FPropertySpan& Span,
                  const FString& Mount)
{
	const auto Is = [&Span](FStringView Name) { return Span.Name.Equals(Name, ESearchCase::IgnoreCase); };
	if (Is(Player))
	{
		return PlayerReference(Package, Span, Mount);
	}
	if (Is(TEXT("AutoClear")) || Is(TEXT("EnableGenMips")) || Is(TEXT("NewStyleOutput")) || Is(TEXT("SRGB")))
	{
		return Span.Type == TEXT("BoolProperty");
	}
	if (Is(TEXT("NeverStream")) || Is(TEXT("VirtualTextureStreaming")))
	{
		return Span.Type == TEXT("BoolProperty") && Span.bBoolValue == Is(TEXT("NeverStream"));
	}
	if (Is(TEXT("AddressX")) || Is(TEXT("AddressY")))
	{
		return Span.Parameter == TEXT("TextureAddress") && Fields::Address(Package, Span);
	}
	if (Is(TEXT("Filter")))
	{
		return Span.Parameter == TEXT("TextureFilter") && Fields::Filter(Package, Span);
	}
	if (Is(TEXT("LODGroup")))
	{
		const FStringView Group = Fields::EnumName(Package, Span, TEXT("TextureGroup::"));
		return Span.Parameter == TEXT("TextureGroup") && Group.StartsWith(TEXT("TEXTUREGROUP_")) &&
		       Group != TEXT("TEXTUREGROUP_MAX");
	}
	if (Is(TEXT("ClearColor")))
	{
		return Fields::LinearColor(Object, Span);
	}
	if (Is(TEXT("LightingGuid")))
	{
		return Span.Type == TEXT("StructProperty") && Span.Parameter == TEXT("Guid") && Span.Size == 16 &&
		       Span.Relocations.IsEmpty();
	}
	// Inherited texture fields may carry per-platform settings. No
	// additional object reference can supply frames or a second player.
	return !Is(TEXT("CurrentAspectRatio")) && !Is(TEXT("CurrentOrientation")) && !Is(TEXT("NumMips")) &&
	       !Span.Relocations.ContainsByPredicate([](const FRelocation& Fixup)
	                                             { return Fixup.Kind == ERelocation::Object; });
}

bool PlayerField(const FPortableExport& Object, const FPropertySpan& Span, TSet<FGuid>& Players)
{
	// The playlist is transient. Preserve the player's settings and
	// external texture identity without accepting a URL or source object.
	if (!Span.Relocations.IsEmpty())
	{
		return false;
	}
	const auto Is = [&Span](FStringView Name) { return Span.Name.Equals(Name, ESearchCase::IgnoreCase); };
	const uint8* Value = Object.Data.GetData() + Span.Offset;
	if (Is(TEXT("PlayerGuid")))
	{
		if (Span.Type != TEXT("StructProperty") || Span.Parameter != TEXT("Guid") || Span.Size != 16)
		{
			return false;
		}
		FGuid Id;
		FMemory::Memcpy(&Id, Value, sizeof(Id));
		if (!Id.IsValid() || Players.Contains(Id))
		{
			return false;
		}
		Players.Add(Id);
		return true;
	}
	if (Is(TEXT("NativeAudioOut")) || Is(TEXT("PlayOnOpen")) || Is(TEXT("Shuffle")) || Is(TEXT("Loop")))
	{
		return Span.Type == TEXT("BoolProperty");
	}
	if (Is(TEXT("PlaylistIndex")))
	{
		return Span.Type == TEXT("IntProperty") && Span.Size == 4 &&
		       FPlatformMemory::ReadUnaligned<int32>(Value) >= INDEX_NONE;
	}
	if (Is(TEXT("CacheAhead")) || Is(TEXT("CacheBehind")) || Is(TEXT("CacheBehindGame")) || Is(TEXT("TimeDelay")))
	{
		return Span.Type == TEXT("StructProperty") && Span.Parameter == TEXT("Timespan") && Span.Size == 8 &&
		       (Is(TEXT("TimeDelay")) || FPlatformMemory::ReadUnaligned<int64>(Value) >= 0);
	}
	if (Is(TEXT("HorizontalFieldOfView")) || Is(TEXT("VerticalFieldOfView")))
	{
		return Span.Type == TEXT("FloatProperty") && Span.Size == 4 &&
		       FMath::IsFinite(FPlatformMemory::ReadUnaligned<float>(Value));
	}
	if (Is(TEXT("ViewRotation")))
	{
		return Span.Type == TEXT("StructProperty") && Span.Parameter == TEXT("Rotator") && Span.Size == 24 &&
		       FMath::IsFinite(FPlatformMemory::ReadUnaligned<double>(Value)) &&
		       FMath::IsFinite(FPlatformMemory::ReadUnaligned<double>(Value + 8)) &&
		       FMath::IsFinite(FPlatformMemory::ReadUnaligned<double>(Value + 16));
	}
	return false;
}

bool NativeLayout(const FPortablePackage& Package, const FPortableExport& Object, const FPortableImport& Type)
{
	if (Object.Template >= 0 || (Object.ObjectFlags & RF_ClassDefaultObject) || Object.Super || Object.ScriptStart ||
	    (!Object.Relocations.IsEmpty() && Object.Relocations.Last().Offset >= Object.ScriptEnd))
	{
		return false;
	}
	const FPortableImport& Defaults = Package.Imports[-Object.Template - 1];
	if (Defaults.Outer != Type.Outer || Defaults.ClassPackage != Module || Defaults.ClassName != Type.ObjectName ||
	    Defaults.ObjectName != TEXT("Default__") + Type.ObjectName)
	{
		return false;
	}

	// Slot validation checks the optional UObject GUID itself. A player
	// ends there. A surface has exactly one pair of UTexture strip flags.
	const int32 Size = Object.Data.Num() - Object.ScriptEnd;
	if (Size < 4)
	{
		return false;
	}
	const uint8* Tail = Object.Data.GetData() + Object.ScriptEnd;
	const int32 GuidSize = FPlatformMemory::ReadUnaligned<uint32>(Tail) ? 20 : 4;
	if (Type.ObjectName == Player)
	{
		return Size == GuidSize;
	}
	return Size == GuidSize + 2 && (Tail[GuidSize] == 1 || Tail[GuidSize] == 5) && Tail[GuidSize + 1] == 0;
}
} // namespace Media

bool FMediaValidation::Check(const FPortablePackage& Package, const FPortableExport& Object,
                             TConstArrayView<FPropertySpan> Spans, FString& Error)
{
	if (Object.Class >= 0)
	{
		return true;
	}
	const FPortableImport& Type = Package.Imports[-Object.Class - 1];
	const bool bPlayer = Type.ObjectName == Media::Player;
	if ((!bPlayer && Type.ObjectName != Media::Surface) || Package.Imports[-Type.Outer - 1].ObjectName != Media::Module)
	{
		return true;
	}
	if (!Media::NativeLayout(Package, Object, Type))
	{
		Error = TEXT("Invalid media descriptor.");
		return false;
	}
	const int32 PriorCount = Players.Num();
	for (const FPropertySpan& Span : Spans)
	{
		if (Span.bSkipped)
		{
			continue;
		}
		if (Span.Number || Span.ArrayIndex ||
		    !(bPlayer ? Media::PlayerField(Object, Span, Players) : Media::SurfaceField(Package, Object, Span, Mount)))
		{
			Error = TEXT("Invalid media property ") + FString(Span.Name);
			return false;
		}
	}
	if (bPlayer && PriorCount == Players.Num())
	{
		Error = TEXT("Missing persistent media player identity.");
		return false;
	}
	return true;
}
} // namespace ModContent::Texture
