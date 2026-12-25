// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentAdapters.cpp
 * @brief Applies slot changes through the target's native asset setters.
 */
#include "ModContentAdapters.h"

#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/AnimationAsset.h"
#include "Components/AudioComponent.h"
#include "Components/DecalComponent.h"
#include "Components/Image.h"
#include "Components/MeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#if MODCONVENIENCE_WITH_NIAGARA
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#endif
#include "Particles/ParticleSystem.h"
#include "Particles/ParticleSystemComponent.h"
#include "Sound/SoundBase.h"
#include "Styling/SlateBrush.h"

namespace Mod
{
namespace
{
UAnimSingleNodeInstance* SinglePlayer(USkeletalMeshComponent* Component)
{
	return Component->GetAnimationMode() == EAnimationMode::AnimationSingleNode ? Component->GetSingleNodeInstance()
	                                                                            : nullptr;
}

bool SetSingleAnimation(USkeletalMeshComponent* Component, UAnimationAsset* Asset)
{
	auto* Player = SinglePlayer(Component);
	if (!Player)
	{
		return false;
	}
	const bool bPlaying = Player->IsPlaying();
	const float Time = Player->GetCurrentTime();
	Player->SetAnimationAsset(Asset, Player->IsLooping(), Player->GetPlayRate());
	if (!IsValid(Player))
	{
		return false;
	}
	if (Asset)
	{
		Player->SetPosition(FMath::Min(Time, Player->GetLength()), false);
	}
	Player->SetPlaying(bPlaying);
	return Player->GetCurrentAsset() == Asset;
}

UObject* MeshAsset(UMeshComponent* Component)
{
	if (auto* Static = Cast<UStaticMeshComponent>(Component))
	{
		return Static->GetStaticMesh();
	}
	if (auto* Skinned = Cast<USkeletalMeshComponent>(Component))
	{
		return Skinned->GetSkeletalMeshAsset();
	}
	return nullptr;
}

TContentTarget<UMaterialInterface> MeshMaterial(UMeshComponent* Target, int32 Index, FName Slot)
{
	if (!IsInGameThread() || !IsValid(Target))
	{
		return {};
	}
	auto Locate = [Target, Index, Slot] { return Slot.IsNone() ? Index : Target->GetMaterialIndex(Slot); };
	const int32 Initial = Locate();
	if (Initial < 0 || Initial >= Target->GetNumMaterials())
	{
		return {};
	}

	Convenience::FSlotTarget Access;
	Access.Owner = Target;
	Access.Property = TEXT("Material");
	Access.Index = Index;
	Access.Name = Slot;
	Access.Read = [Target, Locate]() -> UObject*
	{
		const int32 Element = Locate();
		return Element >= 0 && Element < Target->GetNumMaterials() ? Target->GetMaterial(Element) : nullptr;
	};
	auto Set = [Target, Locate](UMaterialInterface* Value)
	{
		const int32 Element = Locate();
		if (Element < 0 || Element >= Target->GetNumMaterials())
		{
			return false;
		}
		Target->SetMaterial(Element, Value);
		return true;
	};
	Access.Write = [Set](UObject* Asset) { return Set(Cast<UMaterialInterface>(Asset)); };
	// Restoring an inherited material must remove the component override.
	UMaterialInterface* Original =
	    Target->OverrideMaterials.IsValidIndex(Initial) ? Target->OverrideMaterials[Initial].Get() : nullptr;
	Access.Restore = [Set, Saved = TStrongObjectPtr<UMaterialInterface>(Original)] { return Set(Saved.Get()); };
	Access.NeedsUpdate =
	    [Target, Locate, Previous = TWeakObjectPtr<UObject>(MeshAsset(Target)), LastIndex = Initial]() mutable
	{
		UObject* Mesh = MeshAsset(Target);
		const int32 Element = Locate();
		const bool bChanged = Mesh != Previous.Get() || Element != LastIndex;
		Previous = Mesh;
		LastIndex = Element;
		return bChanged && Element >= 0 && Element < Target->GetNumMaterials();
	};
	return {MoveTemp(Access)};
}

template <class AssetType> TContentTarget<AssetType> ImageBrush(UImage* Image)
{
	if (!IsInGameThread() || !IsValid(Image))
	{
		return {};
	}
	Convenience::FSlotTarget Access;
	Access.Owner = Image;
	Access.Property = TEXT("Brush");
	Access.Read = [Image] { return Image->GetBrush().GetResourceObject(); };
	Access.Write = [Image](UObject* Resource)
	{
		Image->SetBrushResourceObject(Resource);
		return true;
	};
	// Keep the complete original brush, including its size, tint and margins.
	Access.Restore = [Image, Brush = Image->GetBrush()]
	{
		Image->SetBrush(Brush);
		return true;
	};
	return {MoveTemp(Access)};
}
} // namespace

TContentTarget<USkeletalMesh>
TContentAdapter<USkeletalMeshComponent, USkeletalMesh>::Make(USkeletalMeshComponent* Target)
{
	return Property(Target, &USkeletalMeshComponent::GetSkeletalMeshAsset,
	                &USkeletalMeshComponent::SetSkeletalMeshAsset);
}

TContentTarget<UStaticMesh> TContentAdapter<UStaticMeshComponent, UStaticMesh>::Make(UStaticMeshComponent* Target)
{
	return Property(Target, &UStaticMeshComponent::GetStaticMesh, &UStaticMeshComponent::SetStaticMesh);
}

TContentTarget<UAnimationAsset>
TContentAdapter<USkeletalMeshComponent, UAnimationAsset>::Make(USkeletalMeshComponent* Target)
{
	if (!IsInGameThread() || !IsValid(Target) || !SinglePlayer(Target))
	{
		return {};
	}
	return Property(
	    Target,
	    [](USkeletalMeshComponent* Component)
	    {
		    auto* Player = SinglePlayer(Component);
		    return Player ? Player->GetCurrentAsset() : nullptr;
	    },
	    &SetSingleAnimation);
}

TContentTarget<UMaterialInterface> TContentAdapter<UMeshComponent, UMaterialInterface>::Make(UMeshComponent* Target,
                                                                                             int32 ElementIndex)
{
	return MeshMaterial(Target, ElementIndex, NAME_None);
}

TContentTarget<UMaterialInterface> TContentAdapter<UMeshComponent, UMaterialInterface>::Make(UMeshComponent* Target,
                                                                                             FName MaterialSlot)
{
	return MeshMaterial(Target, INDEX_NONE, MaterialSlot);
}

TContentTarget<UMaterialInterface> TContentAdapter<UDecalComponent, UMaterialInterface>::Make(UDecalComponent* Target)
{
	return Property(Target, &UDecalComponent::GetDecalMaterial, &UDecalComponent::SetDecalMaterial);
}

TContentTarget<UTexture> TContentAdapter<UMaterialInstanceDynamic, UTexture>::Make(UMaterialInstanceDynamic* Target,
                                                                                   FName ParameterName)
{
	UTexture* Existing = nullptr;
	if (!IsInGameThread() || !IsValid(Target) || ParameterName.IsNone() ||
	    !Target->GetTextureParameterValue(FMaterialParameterInfo(ParameterName), Existing))
	{
		return {};
	}
	Convenience::FSlotTarget Access;
	Access.Owner = Target;
	Access.Property = TEXT("TextureParameter");
	Access.Name = ParameterName;
	Access.Read = [Target, ParameterName] { return Target->K2_GetTextureParameterValue(ParameterName); };
	Access.Write = [Target, ParameterName](UObject* Asset)
	{
		Target->SetTextureParameterValue(ParameterName, Cast<UTexture>(Asset));
		return IsValid(Target) && Target->K2_GetTextureParameterValue(ParameterName) == Asset;
	};
	return {MoveTemp(Access)};
}

TContentTarget<USoundBase> TContentAdapter<UAudioComponent, USoundBase>::Make(UAudioComponent* Target)
{
	return Property(Target, &UAudioComponent::GetSound, &UAudioComponent::SetSound);
}

#if MODCONVENIENCE_WITH_NIAGARA
TContentTarget<UNiagaraSystem> TContentAdapter<UNiagaraComponent, UNiagaraSystem>::Make(UNiagaraComponent* Target)
{
	return Property(Target, &UNiagaraComponent::GetAsset,
	                [](UNiagaraComponent* Component, UNiagaraSystem* System) { Component->SetAsset(System, false); });
}
#endif

TContentTarget<UParticleSystem>
TContentAdapter<UParticleSystemComponent, UParticleSystem>::Make(UParticleSystemComponent* Target)
{
	return Property(
	    Target, [](UParticleSystemComponent* Component)
	    { return Cast<UParticleSystem>(Component->GetFXSystemAsset()); }, &UParticleSystemComponent::SetTemplate);
}

TContentTarget<UTexture2D> TContentAdapter<UImage, UTexture2D>::Make(UImage* Target)
{
	return ImageBrush<UTexture2D>(Target);
}

TContentTarget<UMaterialInterface> TContentAdapter<UImage, UMaterialInterface>::Make(UImage* Target)
{
	return ImageBrush<UMaterialInterface>(Target);
}
} // namespace Mod
