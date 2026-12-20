// Copyright (c) 2026 Nelaric Contributors
/** @file ModPortableAdapters.cpp
 * @brief Routes exports that contain platform-dependent data to semantic compilers.
 */
#include "ModPortableAdapters.h"

#include "Animation/ModAnimationCompiler.h"
#include "Audio/ModAudioCompiler.h"
#include "Font/ModFontFaceFormat.h"
#include "Material/ModMaterialCompiler.h"
#include "Niagara/ModVectorFieldFormat.h"
#include "Physics/ModPhysicsCompiler.h"
#include "SkeletalMesh/ModSkeletalMeshCompiler.h"
#include "StaticMesh/ModStaticMeshCompiler.h"
#include "Texture/ModTextureCompiler.h"

#include "Animation/AnimSequence.h"
#include "Animation/MorphTarget.h"
#include "Engine/FontFace.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Fonts/CompositeFont.h"
#include "Materials/MaterialInterface.h"
#include "NavCollision.h"
#include "PhysicsEngine/BodySetup.h"
#include "Serialization/BulkDataScopedLock.h"
#include "Serialization/MemoryWriter.h"
#include "Sound/SoundSourceBus.h"
#include "Sound/SoundWave.h"
#include "UObject/EditorObjectVersion.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "VectorField/VectorFieldStatic.h"

namespace Mod::Editor
{
namespace
{
bool CompileVectorField(UVectorFieldStatic& Field, FArchive& Properties,
                        TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource, FString& Error)
{
	using namespace ModContent::VectorField;
	FGrid Grid;
	Grid.Size = FIntVector(Field.SizeX, Field.SizeY, Field.SizeZ);
	Grid.CPUAccess = Field.bAllowCPUAccess ? 1u : 0u;
	const int32 Bytes = Grid.DataSize();
	if (Field.IsTemplate() || !Bytes || Field.SourceData.GetBulkDataSize() != Bytes || Field.SourceData.IsLocked())
	{
		Error = TEXT("Missing or invalid vector field grid for ") + Field.GetPathName();
		return false;
	}

	// PostLoad may have discarded the bulk copy after uploading the volume.
	// A read lock reloads the original half floats, including the fourth
	// lane, even when the field does not keep a CPU sampling array.
	ModContent::FResourceSlot Slot;
	Slot.Kind = Kind;
	Slot.Version = Version;
	{
		TBulkDataScopedReadLock<uint8> Samples(Field.SourceData);
		if (!Samples.GetData() || Samples.Num() != Bytes)
		{
			Error = TEXT("Cannot read the vector field volume for ") + Field.GetPathName();
			return false;
		}
		FMemoryWriter Writer(Slot.Input, true);
		Grid.Serialize(Writer);
		Slot.Input.Append(Samples.GetData(), Bytes);
	}

	Field.UObject::Serialize(Properties);
	return !Properties.IsError() && AddResource(MoveTemp(Slot));
}

bool CompileFontFace(UFontFace& Face, FArchive& Properties, TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource,
                     FString& Error)
{
	// The game derives its filename from the mounted package and export.
	// Retain the original import path only in the uncooked source snapshot.
	TGuardValue<FString> Filename(Face.SourceFilename, FString());
	if (Face.IsTemplate() || Face.LoadingPolicy == EFontLoadingPolicy::Inline)
	{
		Face.Serialize(Properties);
		return !Properties.IsError();
	}

	using namespace ModContent::FontFace;
	ModContent::FResourceSlot Slot;
	Slot.Kind = Kind;
	Slot.Version = Version;
	const auto& Source = Face.FontFaceData->GetData();
	if (Source.IsEmpty() || Source.Num() >= ModContent::MaxSectionSize)
	{
		Error = TEXT("Missing or oversized font payload for ") + Face.GetPathName();
		return false;
	}
	if (Face.LoadingPolicy == EFontLoadingPolicy::Stream)
	{
		// FreeType opens the file directly. Its first byte is the first
		// byte of the font, with no Slate array count in front of it.
		Slot.Input.Add(static_cast<uint8>(EPolicy::Stream));
		Slot.Input.Append(Source);
	}
	else if (Face.LoadingPolicy == EFontLoadingPolicy::LazyLoad)
	{
		// Lazy loading consumes FFontFaceData, including any glyph geometry.
		FMemoryWriter Writer(Slot.Input, true);
		uint8 Policy = static_cast<uint8>(EPolicy::LazyLoad);
		Writer << Policy;
		Face.FontFaceData->Serialize(Writer);
	}
	TConstArrayView<uint8> File;
	if (!ReadFile(Slot, File))
	{
		Error = TEXT("Unsupported or invalid external font data for ") + Face.GetPathName();
		return false;
	}

	Properties.UsingCustomVersion(FEditorObjectVersion::GUID);
	Properties.UsingCustomVersion(FUE5MainStreamObjectVersion::GUID);
	Face.UObject::Serialize(Properties);
	return !Properties.IsError() && AddResource(MoveTemp(Slot));
}
} // namespace

bool TrySerializePortableResource(UObject& Object, FArchive& Properties,
                                  TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource, bool& bHandled,
                                  FString& Error)
{
	bHandled = true;
	const UClass* Type = Object.GetClass();
	if (Type == UVectorFieldStatic::StaticClass())
	{
		return CompileVectorField(*CastChecked<UVectorFieldStatic>(&Object), Properties, AddResource, Error);
	}
	if (Type == UFontFace::StaticClass())
	{
		return CompileFontFace(*CastChecked<UFontFace>(&Object), Properties, AddResource, Error);
	}
	if (Object.IsA<UTexture>())
	{
		return CompileTexture(Object, Properties, AddResource, Error);
	}
	if (Object.IsA<UMaterialInterface>())
	{
		return CompileMaterial(Object, Properties, AddResource, Error);
	}
	if (Object.IsA<UStaticMesh>())
	{
		return CompileStaticMesh(Object, Properties, AddResource, Error);
	}
	if (Object.IsA<USkeletalMesh>() || Object.IsA<UMorphTarget>())
	{
		return CompileSkeletalMesh(Object, Properties, AddResource, Error);
	}
	if (Object.IsA<UBodySetup>() || Object.IsA<UNavCollision>())
	{
		return CompilePhysics(Object, Properties, AddResource, Error);
	}
	if (Type == UAnimSequence::StaticClass())
	{
		return CompileAnimation(Object, Properties, AddResource, Error);
	}
	if (Type == USoundWave::StaticClass() || Type == USoundSourceBus::StaticClass())
	{
		return CompileAudio(Object, Properties, AddResource, Error);
	}
	// A derived class may add data after the base record. Never silently serialize the base layout alone.
	if (Object.IsA<UAnimSequence>() || Object.IsA<USoundWave>())
	{
		Error =
		    TEXT("Unsupported derived asset serializer ") + Type->GetPathName() + TEXT(" for ") + Object.GetPathName();
		return false;
	}
	bHandled = false;
	return true;
}
} // namespace Mod::Editor
