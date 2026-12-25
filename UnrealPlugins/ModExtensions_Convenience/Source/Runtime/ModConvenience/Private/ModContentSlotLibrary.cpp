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
UModContentSlotLibrary::CreateSkeletalMeshBinding(USkeletalMeshComponent* Target, FName SlotId,
                                                  const FOnModSkeletalMeshSlotChanged& OnChanged,
                                                  const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModSkeletalMeshContentSlot>(
	    Mod::TContentAdapter<USkeletalMeshComponent, USkeletalMesh>::Make(Target).Access, USkeletalMesh::StaticClass(),
	    SlotId, OnChanged, OnChangedSimple);
}

UModStaticMeshContentSlot* UModContentSlotLibrary::CreateStaticMeshBinding(UStaticMeshComponent* Target, FName SlotId,
                                                                           const FOnModStaticMeshSlotChanged& OnChanged,
                                                                           const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModStaticMeshContentSlot>(
	    Mod::TContentAdapter<UStaticMeshComponent, UStaticMesh>::Make(Target).Access, UStaticMesh::StaticClass(),
	    SlotId, OnChanged, OnChangedSimple);
}

UModAnimationContentSlot* UModContentSlotLibrary::CreateAnimationBinding(USkeletalMeshComponent* Target, FName SlotId,
                                                                         const FOnModAnimationSlotChanged& OnChanged,
                                                                         const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModAnimationContentSlot>(
	    Mod::TContentAdapter<USkeletalMeshComponent, UAnimationAsset>::Make(Target).Access,
	    UAnimationAsset::StaticClass(), SlotId, OnChanged, OnChangedSimple);
}

UModMaterialContentSlot* UModContentSlotLibrary::CreateMaterialBinding(UMeshComponent* Target, int32 ElementIndex,
                                                                       FName SlotId,
                                                                       const FOnModMaterialSlotChanged& OnChanged,
                                                                       const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModMaterialContentSlot>(
	    Mod::TContentAdapter<UMeshComponent, UMaterialInterface>::Make(Target, ElementIndex).Access,
	    UMaterialInterface::StaticClass(), SlotId, OnChanged, OnChangedSimple);
}

UModMaterialContentSlot* UModContentSlotLibrary::CreateMaterialByNameBinding(UMeshComponent* Target, FName MaterialSlot,
                                                                             FName SlotId,
                                                                             const FOnModMaterialSlotChanged& OnChanged,
                                                                             const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModMaterialContentSlot>(
	    Mod::TContentAdapter<UMeshComponent, UMaterialInterface>::Make(Target, MaterialSlot).Access,
	    UMaterialInterface::StaticClass(), SlotId, OnChanged, OnChangedSimple);
}

UModMaterialContentSlot* UModContentSlotLibrary::CreateDecalMaterialBinding(UDecalComponent* Target, FName SlotId,
                                                                            const FOnModMaterialSlotChanged& OnChanged,
                                                                            const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModMaterialContentSlot>(
	    Mod::TContentAdapter<UDecalComponent, UMaterialInterface>::Make(Target).Access,
	    UMaterialInterface::StaticClass(), SlotId, OnChanged, OnChangedSimple);
}

UModTextureContentSlot* UModContentSlotLibrary::CreateTextureParameterBinding(UMaterialInstanceDynamic* Target,
                                                                              FName ParameterName, FName SlotId,
                                                                              const FOnModTextureSlotChanged& OnChanged,
                                                                              const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModTextureContentSlot>(
	    Mod::TContentAdapter<UMaterialInstanceDynamic, UTexture>::Make(Target, ParameterName).Access,
	    UTexture::StaticClass(), SlotId, OnChanged, OnChangedSimple);
}

UModSoundContentSlot* UModContentSlotLibrary::CreateSoundBinding(UAudioComponent* Target, FName SlotId,
                                                                 const FOnModSoundSlotChanged& OnChanged,
                                                                 const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModSoundContentSlot>(
	    Mod::TContentAdapter<UAudioComponent, USoundBase>::Make(Target).Access, USoundBase::StaticClass(), SlotId,
	    OnChanged, OnChangedSimple);
}

#if MODCONVENIENCE_WITH_NIAGARA
UModNiagaraContentSlot*
UModNiagaraContentSlotLibrary::CreateNiagaraSystemBinding(UNiagaraComponent* Target, FName SlotId,
                                                          const FOnModNiagaraSlotChanged& OnChanged,
                                                          const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModNiagaraContentSlot>(
	    Mod::TContentAdapter<UNiagaraComponent, UNiagaraSystem>::Make(Target).Access, UNiagaraSystem::StaticClass(),
	    SlotId, OnChanged, OnChangedSimple);
}
#endif

UModParticleSystemContentSlot*
UModContentSlotLibrary::CreateParticleSystemBinding(UParticleSystemComponent* Target, FName SlotId,
                                                    const FOnModParticleSystemSlotChanged& OnChanged,
                                                    const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModParticleSystemContentSlot>(
	    Mod::TContentAdapter<UParticleSystemComponent, UParticleSystem>::Make(Target).Access,
	    UParticleSystem::StaticClass(), SlotId, OnChanged, OnChangedSimple);
}

UModTexture2DContentSlot* UModContentSlotLibrary::CreateBrushTextureBinding(UImage* Target, FName SlotId,
                                                                            const FOnModTexture2DSlotChanged& OnChanged,
                                                                            const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModTexture2DContentSlot>(
	    Mod::TContentAdapter<UImage, UTexture2D>::Make(Target).Access, UTexture2D::StaticClass(), SlotId, OnChanged,
	    OnChangedSimple);
}

UModMaterialContentSlot* UModContentSlotLibrary::CreateBrushMaterialBinding(UImage* Target, FName SlotId,
                                                                            const FOnModMaterialSlotChanged& OnChanged,
                                                                            const FOnModSlotUpdated& OnChangedSimple)
{
	return Mod::Convenience::BindBlueprint<UModMaterialContentSlot>(
	    Mod::TContentAdapter<UImage, UMaterialInterface>::Make(Target).Access, UMaterialInterface::StaticClass(),
	    SlotId, OnChanged, OnChangedSimple);
}

bool UModContentSlotLibrary::CanBindVariable(const FProperty& Field)
{
	return Field.GetClass() == FObjectProperty::StaticClass() && Field.ArrayDim == 1 &&
	       Field.HasAnyPropertyFlags(CPF_BlueprintVisible) &&
	       !Field.HasAnyPropertyFlags(CPF_BlueprintReadOnly | CPF_EditConst | CPF_Parm | CPF_EditorOnly |
	                                  CPF_InstancedReference | CPF_PersistentInstance);
}

UModObjectContentSlot* UModContentSlotLibrary::CreateVariableBinding(UObject* Target, FName Variable, FName SlotId,
                                                                     const FOnModObjectSlotChanged& OnChanged,
                                                                     const FOnModSlotUpdated& OnChangedSimple)
{
	if (!IsInGameThread() || !IsValid(Target) || Variable.IsNone())
	{
		return nullptr;
	}
	const auto* Field = FindFProperty<FObjectProperty>(Target->GetClass(), Variable);
	if (!Field || !CanBindVariable(*Field))
	{
		return nullptr;
	}

	// Reacquire the property by name. Never retain a VM pin address or a
	// reflection field that could be replaced by Blueprint recompilation.
	const auto Resolve = [Target, Variable, Expected = TWeakObjectPtr<UClass>(Field->PropertyClass.Get())]
	{
		auto* Property = FindFProperty<FObjectProperty>(Target->GetClass(), Variable);
		return Property && CanBindVariable(*Property) && Property->PropertyClass == Expected.Get() ? Property : nullptr;
	};
	Mod::Convenience::FSlotTarget Access;
	Access.Owner = Target;
	Access.Property = TEXT("Variable");
	Access.Name = Variable;
	Access.Read = [Target, Resolve]() -> UObject*
	{
		auto* Property = Resolve();
		return Property ? Property->GetObjectPropertyValue_InContainer(Target) : nullptr;
	};
	Access.Write = [Target, Resolve](UObject* Asset)
	{
		auto* Property = Resolve();
		if (!Property || (Asset && !Asset->IsA(Property->PropertyClass)))
		{
			return false;
		}
		Property->SetObjectPropertyValue_InContainer(Target, Asset);
		return true;
	};
	return Mod::Convenience::BindBlueprint<UModObjectContentSlot>(MoveTemp(Access), Field->PropertyClass, SlotId,
	                                                              OnChanged, OnChangedSimple);
}
