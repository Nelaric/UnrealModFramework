// Copyright (c) 2026 Nelaric Contributors
/** @file ModRigVMCompiler.cpp
 * @brief Prepares compiled RigVM assets through public save callbacks.
 * @details The host and generated class own their bytecode and hierarchy
 * formats. This adapter leaves their native serializers in control.
 */
#include "ModRigVMCompiler.h"

#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"

namespace Mod::Editor
{
namespace
{
// Query the native declaration so a generated field cannot stand in
// for the executable object. No dependency on optional plugin modules.
UObject* DefaultMember(UClass* NativeType, UObject* Default, const FName Name)
{
	const auto* Field = FindFProperty<FObjectPropertyBase>(NativeType, Name);
	UObject* Value = Field ? Field->GetObjectPropertyValue_InContainer(Default) : nullptr;
	return IsValid(Value) && Value->IsA(Field->PropertyClass) ? Value : nullptr;
}
} // namespace

bool PrepareRigVMDefaults(UPackage& Package, FObjectSaveContextData& Context, FString& Error)
{
	// A fully loaded generated class already has its native metaclass
	// registered. Do not load a plugin merely to inspect other assets.
	UClass* Generated = FindObject<UClass>(nullptr, TEXT("/Script/RigVM.RigVMBlueprintGeneratedClass"));
	if (!Generated)
	{
		return true;
	}

	UClass* Host = FindObject<UClass>(nullptr, TEXT("/Script/RigVM.RigVMHost"));
	UClass* ControlRig = FindObject<UClass>(nullptr, TEXT("/Script/ControlRig.ControlRig"));
	TArray<UObject*> Roots;
	GetObjectsWithPackage(&Package, Roots, false, RF_Transient | RF_NewerVersionExists);
	for (UObject* Root : Roots)
	{
		if (!Root->IsA(Generated) || !Root->HasAnyFlags(RF_Public | RF_Standalone))
		{
			continue;
		}
		auto* Class = CastChecked<UClass>(Root);
		if (Class->HasAnyClassFlags(CLASS_Deprecated | CLASS_NewerVersionExists))
		{
			continue;
		}

		// The generated class saves its compiled VM inline. Its transient
		// member must never become an extra import just for this check.
		UObject* Default = Class->GetDefaultObject(false);
		if (!Host || !Class->IsChildOf(Host) || !IsValid(Default) || Default->GetClass() != Class ||
		    Default->GetPackage() != &Package || !Default->HasAnyFlags(RF_ClassDefaultObject) ||
		    !DefaultMember(Host, Default, TEXT("VM")))
		{
			Error = TEXT("Missing compiled RigVM class defaults for ") + Class->GetPathName();
			return false;
		}
		if (ControlRig && Class->IsChildOf(ControlRig))
		{
			const UObject* Hierarchy = DefaultMember(ControlRig, Default, TEXT("DynamicHierarchy"));
			if (!Hierarchy || Hierarchy->GetOuter() != Default || Hierarchy->HasAnyFlags(RF_Transient))
			{
				Error = TEXT("Missing runtime Control Rig hierarchy for ") + Class->GetPathName();
				return false;
			}
		}

		// RigVMHost::PreSave builds the GUID and enum path maps from the
		// compiled memory layouts. Dispatch before serializing the class
		// or its default, regardless of their sorted export order.
		TGuardValue<UObject*> Current(Context.Object, Default);
		TGuardValue<EObjectSaveContextPhase> Phase(Context.ObjectSaveContextPhase, EObjectSaveContextPhase::PreSave);
		Default->PreSave(FObjectPreSaveContext(Context));
	}
	return true;
}
} // namespace Mod::Editor
