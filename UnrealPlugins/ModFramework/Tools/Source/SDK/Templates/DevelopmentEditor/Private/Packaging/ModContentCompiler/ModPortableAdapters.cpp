// Copyright (c) 2026 Nelaric Contributors
/** @file ModPortableAdapters.cpp
 * @brief Routes exports that contain platform-dependent data to semantic compilers.
 */
#include "ModPortableAdapters.h"

#include "Animation/ModAnimationCompiler.h"
#include "Audio/ModAudioCompiler.h"
#include "Material/ModMaterialCompiler.h"
#include "Physics/ModPhysicsCompiler.h"
#include "SkeletalMesh/ModSkeletalMeshCompiler.h"
#include "StaticMesh/ModStaticMeshCompiler.h"
#include "Texture/ModTextureCompiler.h"

#include "Animation/AnimSequence.h"
#include "Animation/MorphTarget.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInterface.h"
#include "NavCollision.h"
#include "PhysicsEngine/BodySetup.h"
#include "Sound/SoundSourceBus.h"
#include "Sound/SoundWave.h"

namespace Mod::Editor
{
bool TrySerializePortableResource(UObject& Object, FArchive& Properties,
                                  TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource, bool& bHandled,
                                  FString& Error)
{
	bHandled = true;
	const UClass* Type = Object.GetClass();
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
