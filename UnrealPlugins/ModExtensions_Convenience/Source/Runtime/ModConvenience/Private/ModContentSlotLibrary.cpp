// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentSlotLibrary.cpp
 * @brief Shares native adapters and deferred delivery with Blueprint slots.
 */
#include "ModContentSlotLibrary.h"

#include "ModContentAdapters.h"
#include "UObject/UnrealType.h"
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

namespace Mod::Convenience
{
template <class SlotType, class EventType>
SlotType* BindBlueprint(FSlotTarget Target, UClass* AssetType, FName SlotId, const EventType& OnChanged,
                        const FOnModSlotUpdated& OnChangedSimple)
{
	if (!IsInGameThread() || (OnChanged.IsBound() && OnChangedSimple.IsBound()))
	{
		return nullptr;
	}
	TStrongObjectPtr<SlotType> Slot(::NewObject<SlotType>());
	FSlotUpdate Notify;
	if (OnChanged.IsBound() || OnChangedSimple.IsBound())
	{
		// The event needs a stable typed object even when no graph variable
		// stores the return value. The object holds only a weak slot handle.
		Notify = [Slot, OnChanged, OnChangedSimple](FSlotHandle)
		{
			if (OnChanged.IsBound())
			{
				OnChanged.Execute(Slot.Get());
			}
			else
			{
				OnChangedSimple.ExecuteIfBound();
			}
		};
	}
	auto Handle = RegisterSlot(MoveTemp(Target), AssetType, SlotId, MoveTemp(Notify));
	if (!Handle.IsBound())
	{
		return nullptr;
	}
	Slot->Initialize(MoveTemp(Handle));
	return Slot.Get();
}
} // namespace Mod::Convenience

UModSkeletalMeshContentSlot*
UModContentSlotLibrary::BindSkeletalMeshContentSlot(USkeletalMeshComponent* Target, FName SlotId,
                                                    const FOnModSkeletalMeshSlotChanged& OnChanged,
                                                    const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModSkeletalMeshContentSlot>(
	    Mod::SkeletalMesh(Target).Access, USkeletalMesh::StaticClass(), SlotId, OnChanged, OnChangedSimple);
}

UModStaticMeshContentSlot*
UModContentSlotLibrary::BindStaticMeshContentSlot(UStaticMeshComponent* Target, FName SlotId,
                                                  const FOnModStaticMeshSlotChanged& OnChanged,
                                                  const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModStaticMeshContentSlot>(
	    Mod::StaticMesh(Target).Access, UStaticMesh::StaticClass(), SlotId, OnChanged, OnChangedSimple);
}

UModAnimationContentSlot* UModContentSlotLibrary::BindAnimationContentSlot(USkeletalMeshComponent* Target, FName SlotId,
                                                                           const FOnModAnimationSlotChanged& OnChanged,
                                                                           const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModAnimationContentSlot>(
	    Mod::Animation(Target).Access, UAnimationAsset::StaticClass(), SlotId, OnChanged, OnChangedSimple);
}

UModMaterialContentSlot* UModContentSlotLibrary::BindMaterialContentSlot(UMeshComponent* Target, int32 ElementIndex,
                                                                         FName SlotId,
                                                                         const FOnModMaterialSlotChanged& OnChanged,
                                                                         const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModMaterialContentSlot>(Mod::Material(Target, ElementIndex).Access,
	                                                                UMaterialInterface::StaticClass(), SlotId,
	                                                                OnChanged, OnChangedSimple);
}

UModMaterialContentSlot*
UModContentSlotLibrary::BindMaterialByNameContentSlot(UMeshComponent* Target, FName MaterialSlot, FName SlotId,
                                                      const FOnModMaterialSlotChanged& OnChanged,
                                                      const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModMaterialContentSlot>(Mod::MaterialByName(Target, MaterialSlot).Access,
	                                                                UMaterialInterface::StaticClass(), SlotId,
	                                                                OnChanged, OnChangedSimple);
}

UModMaterialContentSlot*
UModContentSlotLibrary::BindDecalMaterialContentSlot(UDecalComponent* Target, FName SlotId,
                                                     const FOnModMaterialSlotChanged& OnChanged,
                                                     const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModMaterialContentSlot>(
	    Mod::DecalMaterial(Target).Access, UMaterialInterface::StaticClass(), SlotId, OnChanged, OnChangedSimple);
}

UModTextureContentSlot*
UModContentSlotLibrary::BindTextureParameterContentSlot(UMaterialInstanceDynamic* Target, FName ParameterName,
                                                        FName SlotId, const FOnModTextureSlotChanged& OnChanged,
                                                        const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModTextureContentSlot>(Mod::TextureParameter(Target, ParameterName).Access,
	                                                               UTexture::StaticClass(), SlotId, OnChanged,
	                                                               OnChangedSimple);
}

UModSoundContentSlot* UModContentSlotLibrary::BindSoundContentSlot(UAudioComponent* Target, FName SlotId,
                                                                   const FOnModSoundSlotChanged& OnChanged,
                                                                   const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModSoundContentSlot>(Mod::Sound(Target).Access, USoundBase::StaticClass(),
	                                                             SlotId, OnChanged, OnChangedSimple);
}

#if MODCONVENIENCE_WITH_NIAGARA
UModNiagaraContentSlot*
UModNiagaraContentSlotLibrary::BindNiagaraSystemContentSlot(UNiagaraComponent* Target, FName SlotId,
                                                            const FOnModNiagaraSlotChanged& OnChanged,
                                                            const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModNiagaraContentSlot>(
	    Mod::NiagaraSystem(Target).Access, UNiagaraSystem::StaticClass(), SlotId, OnChanged, OnChangedSimple);
}
#endif

UModParticleSystemContentSlot*
UModContentSlotLibrary::BindParticleSystemContentSlot(UParticleSystemComponent* Target, FName SlotId,
                                                      const FOnModParticleSystemSlotChanged& OnChanged,
                                                      const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModParticleSystemContentSlot>(
	    Mod::ParticleSystem(Target).Access, UParticleSystem::StaticClass(), SlotId, OnChanged, OnChangedSimple);
}

UModTexture2DContentSlot* UModContentSlotLibrary::BindBrushTextureContentSlot(
    UImage* Target, FName SlotId, const FOnModTexture2DSlotChanged& OnChanged, const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModTexture2DContentSlot>(
	    Mod::BrushTexture(Target).Access, UTexture2D::StaticClass(), SlotId, OnChanged, OnChangedSimple);
}

UModMaterialContentSlot* UModContentSlotLibrary::BindBrushMaterialContentSlot(
    UImage* Target, FName SlotId, const FOnModMaterialSlotChanged& OnChanged, const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModMaterialContentSlot>(
	    Mod::BrushMaterial(Target).Access, UMaterialInterface::StaticClass(), SlotId, OnChanged, OnChangedSimple);
}

bool UModContentSlotLibrary::CanBindVariable(const FProperty& Field)
{
	return Field.GetClass() == FObjectProperty::StaticClass() && Field.ArrayDim == 1 &&
	       Field.HasAnyPropertyFlags(CPF_BlueprintVisible) &&
	       !Field.HasAnyPropertyFlags(CPF_BlueprintReadOnly | CPF_EditConst | CPF_Parm | CPF_EditorOnly |
	                                  CPF_InstancedReference | CPF_PersistentInstance);
}

UModObjectContentSlot* UModContentSlotLibrary::BindContentVariable(UObject* Owner, FName Variable, FName SlotId,
                                                                   const FOnModObjectSlotChanged& OnChanged,
                                                                   const FOnModSlotUpdated& OnChangedSimple)
{
	if (!IsInGameThread() || !IsValid(Owner) || Variable.IsNone())
	{
		return nullptr;
	}
	const auto* Field = FindFProperty<FObjectProperty>(Owner->GetClass(), Variable);
	if (!Field || !CanBindVariable(*Field))
	{
		return nullptr;
	}

	// Reacquire the property by name. Never retain a VM pin address or a
	// reflection field that could be replaced by Blueprint recompilation.
	const auto Resolve = [Owner, Variable, Expected = TWeakObjectPtr<UClass>(Field->PropertyClass.Get())]
	{
		auto* Property = FindFProperty<FObjectProperty>(Owner->GetClass(), Variable);
		return Property && CanBindVariable(*Property) && Property->PropertyClass == Expected.Get() ? Property : nullptr;
	};
	Mod::Convenience::FSlotTarget Target;
	Target.Owner = Owner;
	Target.Property = TEXT("Variable");
	Target.Name = Variable;
	Target.Read = [Owner, Resolve]() -> UObject*
	{
		auto* Property = Resolve();
		return Property ? Property->GetObjectPropertyValue_InContainer(Owner) : nullptr;
	};
	Target.Write = [Owner, Resolve](UObject* Asset)
	{
		auto* Property = Resolve();
		if (!Property || (Asset && !Asset->IsA(Property->PropertyClass)))
		{
			return false;
		}
		Property->SetObjectPropertyValue_InContainer(Owner, Asset);
		return true;
	};
	return Mod::Convenience::BindBlueprint<UModObjectContentSlot>(MoveTemp(Target), Field->PropertyClass, SlotId,
	                                                              OnChanged, OnChangedSimple);
}
