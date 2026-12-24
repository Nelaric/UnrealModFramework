// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentSlotObjects.cpp
 * @brief Exposes concrete asset pins for each Blueprint slot type.
 */
#include "ModContentSlotObjects.h"

#include "Animation/AnimationAsset.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"
#if MODCONVENIENCE_WITH_NIAGARA
#include "ModNiagaraContentSlot.h"
#include "NiagaraSystem.h"
#endif
#include "Particles/ParticleSystem.h"
#include "Sound/SoundBase.h"

USkeletalMesh* UModSkeletalMeshContentSlot::Get() const
{
	return Cast<USkeletalMesh>(Handle.Get());
}

USkeletalMesh* UModSkeletalMeshContentSlot::GetDefault() const
{
	return Cast<USkeletalMesh>(Handle.GetDefault());
}

USkeletalMesh* UModSkeletalMeshContentSlot::GetApplied() const
{
	return Cast<USkeletalMesh>(Handle.GetApplied());
}

UStaticMesh* UModStaticMeshContentSlot::Get() const
{
	return Cast<UStaticMesh>(Handle.Get());
}

UStaticMesh* UModStaticMeshContentSlot::GetDefault() const
{
	return Cast<UStaticMesh>(Handle.GetDefault());
}

UStaticMesh* UModStaticMeshContentSlot::GetApplied() const
{
	return Cast<UStaticMesh>(Handle.GetApplied());
}

UAnimationAsset* UModAnimationContentSlot::Get() const
{
	return Cast<UAnimationAsset>(Handle.Get());
}

UAnimationAsset* UModAnimationContentSlot::GetDefault() const
{
	return Cast<UAnimationAsset>(Handle.GetDefault());
}

UAnimationAsset* UModAnimationContentSlot::GetApplied() const
{
	return Cast<UAnimationAsset>(Handle.GetApplied());
}

UMaterialInterface* UModMaterialContentSlot::Get() const
{
	return Cast<UMaterialInterface>(Handle.Get());
}

UMaterialInterface* UModMaterialContentSlot::GetDefault() const
{
	return Cast<UMaterialInterface>(Handle.GetDefault());
}

UMaterialInterface* UModMaterialContentSlot::GetApplied() const
{
	return Cast<UMaterialInterface>(Handle.GetApplied());
}

UTexture* UModTextureContentSlot::Get() const
{
	return Cast<UTexture>(Handle.Get());
}

UTexture* UModTextureContentSlot::GetDefault() const
{
	return Cast<UTexture>(Handle.GetDefault());
}

UTexture* UModTextureContentSlot::GetApplied() const
{
	return Cast<UTexture>(Handle.GetApplied());
}

UTexture2D* UModTexture2DContentSlot::Get() const
{
	return Cast<UTexture2D>(Handle.Get());
}

UTexture2D* UModTexture2DContentSlot::GetDefault() const
{
	return Cast<UTexture2D>(Handle.GetDefault());
}

UTexture2D* UModTexture2DContentSlot::GetApplied() const
{
	return Cast<UTexture2D>(Handle.GetApplied());
}

USoundBase* UModSoundContentSlot::Get() const
{
	return Cast<USoundBase>(Handle.Get());
}

USoundBase* UModSoundContentSlot::GetDefault() const
{
	return Cast<USoundBase>(Handle.GetDefault());
}

USoundBase* UModSoundContentSlot::GetApplied() const
{
	return Cast<USoundBase>(Handle.GetApplied());
}

#if MODCONVENIENCE_WITH_NIAGARA
UNiagaraSystem* UModNiagaraContentSlot::Get() const
{
	return Cast<UNiagaraSystem>(Handle.Get());
}

UNiagaraSystem* UModNiagaraContentSlot::GetDefault() const
{
	return Cast<UNiagaraSystem>(Handle.GetDefault());
}

UNiagaraSystem* UModNiagaraContentSlot::GetApplied() const
{
	return Cast<UNiagaraSystem>(Handle.GetApplied());
}
#endif

UParticleSystem* UModParticleSystemContentSlot::Get() const
{
	return Cast<UParticleSystem>(Handle.Get());
}

UParticleSystem* UModParticleSystemContentSlot::GetDefault() const
{
	return Cast<UParticleSystem>(Handle.GetDefault());
}

UParticleSystem* UModParticleSystemContentSlot::GetApplied() const
{
	return Cast<UParticleSystem>(Handle.GetApplied());
}

UObject* UModObjectContentSlot::Get() const
{
	return Handle.Get();
}

UObject* UModObjectContentSlot::GetDefault() const
{
	return Handle.GetDefault();
}

UObject* UModObjectContentSlot::GetApplied() const
{
	return Handle.GetApplied();
}
