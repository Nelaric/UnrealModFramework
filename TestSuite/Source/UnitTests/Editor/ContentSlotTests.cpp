// Copyright (c) 2026 Nelaric Contributors
/** @file ContentSlotTests.cpp
 * @brief In-memory checks for native bindings and Blueprint slot nodes.
 */
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && defined(UMF_TEST_CONTENT_SLOTS)

#include "Components/Image.h"
#include "Engine/Texture2D.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ModContentAdapters.h"
#include "ModContentSlotLibrary.h"
#if MODCONVENIENCE_WITH_NIAGARA
#include "ModNiagaraContentSlot.h"
#endif
#include "ModTestSave.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

namespace Mod::Tests
{
namespace
{
using FClassSlot = TContentSlot<UClass>;
static_assert(CContentSlotCallback<decltype([] {}), UClass>);
static_assert(CContentSlotCallback<decltype([](auto) {}), UClass>);
static_assert(CContentSlotCallback<decltype([](const FClassSlot&) {}), UClass>);
static_assert(!CContentSlotCallback<decltype([](UClass*) {}), UClass>);
static_assert(!CContentSlotCallback<decltype([](FClassSlot, int32) {}), UClass>);
static_assert(!CContentSlotCallback<decltype([](TContentSlot<UTexture2D>) {}), UClass>);
static_assert(!CContentSlotCallback<decltype([](auto...) {}), UClass>);

// Resolve a built-in class through the real content selector. No test Mod,
// saved asset or extra editor process is needed.
bool PrepareSlotWorld(FAutomationTestBase& Test, FTestWorld& World)
{
	auto* Bus = World.Get().GetSubsystem<UModExtensionSubsystem>();
	Extension::FContentSlot Slot;
	Slot.AssetType = UClass::StaticClass();
	Slot.Defaults.Add(TEXT("Hero"), FSoftObjectPath(AActor::StaticClass()));
	return Test.TestNotNull(TEXT("World content subsystem"), Bus) &&
	       Test.TestTrue(TEXT("Define a host selection"), Bus->DefineContentSlot(TEXT("Body"), MoveTemp(Slot))) &&
	       ReadyExtensions(Test, World) != nullptr;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FContentSlotBindingsTest,
                                 "Nelaric.TestSuite.Host.UnitTests.Editor.ContentSlots.Bindings",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FContentSlotBindingsTest::RunTest(const FString&)
{
	UClass* Asset = UObject::StaticClass();
	FTestWorld World(true);
	auto Slot = BindContentSlot(Asset, TEXT("Body/Hero"));
	ON_SCOPE_EXIT
	{
		Slot.RemoveBind();
	};
	TestTrue(TEXT("Can bind before readiness"), Slot.IsBound() && !Slot.IsReady());
	TestTrue(TEXT("Pending reads preserve the original"), Slot.Get() == UObject::StaticClass());
	if (!PrepareSlotWorld(*this, World))
	{
		return false;
	}
	World.Tick();
	TestTrue(TEXT("Writes the selection without a callback"), Slot.IsReady() && Asset == AActor::StaticClass());
	TestTrue(TEXT("A base-game choice has no Mod ID"), !Slot.IsOverridden() && Slot.GetModId().IsEmpty());
	TestTrue(TEXT("Original survives the write"), Slot.GetDefault() == UObject::StaticClass());
	TestTrue(TEXT("Restore without removing"), Slot.ApplyDefault() && !Slot.IsApplied() && Slot.IsBound());
	TestTrue(TEXT("Reapply selection"), Slot.Apply() && Slot.GetApplied() == AActor::StaticClass());

	auto Copy = Slot;
	TestTrue(TEXT("A copy can remove the binding"), Copy.RemoveBind());
	TestFalse(TEXT("No second removal"), Slot.RemoveBind());
	TestTrue(TEXT("All handles expire"), !Slot.IsBound() && !Copy.ApplyDefault() && !Slot.Get());
	return TestTrue(TEXT("Unbinding keeps the last write"), Asset == AActor::StaticClass());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FContentSlotCallbacksTest,
                                 "Nelaric.TestSuite.Host.UnitTests.Editor.ContentSlots.Callbacks",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FContentSlotCallbacksTest::RunTest(const FString&)
{
	TObjectPtr<UClass> Asset = UObject::StaticClass();
	FTestWorld World(true);
	if (!PrepareSlotWorld(*this, World))
	{
		return false;
	}
	int32 Calls = 0;
	UClass* Preview = nullptr;
	FClassSlot Slot;
	ON_SCOPE_EXIT
	{
		Slot.RemoveBind();
	};
	Slot = BindContentSlot<UClass>(Asset, TEXT("Body/Hero"),
	                               [&](FClassSlot Updated)
	                               {
		                               ++Calls;
		                               Preview = Updated.Get();
	                               });
	TestEqual(TEXT("Never notify before assignment"), Calls, 0);
	World.Tick();
	World.Tick();
	TestEqual(TEXT("Only one initial event"), Calls, 1);
	TestTrue(TEXT("Preview leaves the field alone"),
	         Preview == AActor::StaticClass() && Asset == UObject::StaticClass());
	TestTrue(TEXT("Explicit application"), Slot.Apply() && Asset == AActor::StaticClass());

	auto Old = Slot;
	Slot = BindContentSlot(Asset, TEXT("Body/Missing"),
	                       [&]
	                       {
		                       ++Calls;
		                       Preview = Slot.Get();
	                       });
	TestFalse(TEXT("Rebinding invalidates the original"), Old.IsBound());
	World.Tick();
	TestEqual(TEXT("The no-argument callback runs once"), Calls, 2);
	TestTrue(TEXT("Rebinding preserves the first default"), Preview == UObject::StaticClass());
	TestTrue(TEXT("Apply fallback"), Slot.Apply() && Asset == UObject::StaticClass());
	Slot = BindContentSlot(Asset, TEXT("Body/Hero"), [&] { ++Calls; });
	TestTrue(TEXT("Remove while notification is pending"), Slot.RemoveBind());
	World.Tick();
	return TestEqual(TEXT("Pending event was cancelled"), Calls, 2);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FContentSlotAdaptersTest,
                                 "Nelaric.TestSuite.Host.UnitTests.Editor.ContentSlots.Adapters",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FContentSlotAdaptersTest::RunTest(const FString&)
{
	FTestWorld World(true);
	auto* Image = NewObject<UImage>(&World.Get());
	auto* First = NewObject<UTexture2D>();
	auto* Second = NewObject<UTexture2D>();
	Image->SetBrushResourceObject(First);
	const FSlateBrush Before = Image->GetBrush();
	auto Slot = BindContentSlot(BrushTexture(Image), TEXT("UI/Portrait"));
	if (!TestTrue(TEXT("Image target captured"), Slot.IsBound() && Slot.GetDefault() == First))
	{
		return false;
	}
	Image->SetBrushResourceObject(Second);
	Image->SetBrushTintColor(FSlateColor(FLinearColor::Red));
	TestTrue(TEXT("Reads actual target"), Slot.GetApplied() == Second);
	TestTrue(TEXT("Restore copies the brush style"), Slot.ApplyDefault() && Image->GetBrush() == Before);
	Slot.RemoveBind();

	int32 Writes = 0;
	auto Access = Property(
	    Image, [](UImage* Target) { return Cast<UTexture2D>(Target->GetBrush().GetResourceObject()); },
	    [&Writes](UImage* Target, UTexture2D* Texture)
	    {
		    ++Writes;
		    Target->SetBrushResourceObject(Texture);
	    });
	auto Custom = BindContentSlot(MoveTemp(Access), TEXT("UI/Custom"));
	Image->SetBrushResourceObject(Second);
	TestTrue(TEXT("A custom setter restores the captured asset"),
	         Custom.ApplyDefault() && Custom.GetApplied() == First);
	Custom.RemoveBind();
	return TestEqual(TEXT("One write through the setter"), Writes, 1);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FContentSlotBlueprintNodesTest,
                                 "Nelaric.TestSuite.Host.UnitTests.Editor.ContentSlots.BlueprintNodes",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FContentSlotBlueprintNodesTest::RunTest(const FString&)
{
	struct FNode
	{
		const TCHAR* Name;
		UClass* SlotType;
		UClass* Library = UModContentSlotLibrary::StaticClass();
	};
	const FNode Nodes[] = {
	    {TEXT("BindSkeletalMeshContentSlot"), UModSkeletalMeshContentSlot::StaticClass()},
	    {TEXT("BindStaticMeshContentSlot"), UModStaticMeshContentSlot::StaticClass()},
	    {TEXT("BindAnimationContentSlot"), UModAnimationContentSlot::StaticClass()},
	    {TEXT("BindMaterialContentSlot"), UModMaterialContentSlot::StaticClass()},
	    {TEXT("BindMaterialByNameContentSlot"), UModMaterialContentSlot::StaticClass()},
	    {TEXT("BindDecalMaterialContentSlot"), UModMaterialContentSlot::StaticClass()},
	    {TEXT("BindTextureParameterContentSlot"), UModTextureContentSlot::StaticClass()},
	    {TEXT("BindSoundContentSlot"), UModSoundContentSlot::StaticClass()},
#if MODCONVENIENCE_WITH_NIAGARA
	    {TEXT("BindNiagaraSystemContentSlot"), UModNiagaraContentSlot::StaticClass(),
	     UModNiagaraContentSlotLibrary::StaticClass()},
#endif
	    {TEXT("BindParticleSystemContentSlot"), UModParticleSystemContentSlot::StaticClass()},
	    {TEXT("BindBrushTextureContentSlot"), UModTexture2DContentSlot::StaticClass()},
	    {TEXT("BindBrushMaterialContentSlot"), UModMaterialContentSlot::StaticClass()},
	    {TEXT("BindContentVariable"), UModObjectContentSlot::StaticClass()},
	};

	UClass* Library = UModContentSlotLibrary::StaticClass();
	for (const auto& Node : Nodes)
	{
		UFunction* Bind = Node.Library->FindFunctionByName(FName(Node.Name));
		if (!TestNotNull(Node.Name, Bind))
		{
			return false;
		}
		const auto* Result = CastField<FObjectProperty>(Bind->GetReturnProperty());
		TestTrue(Node.Name,
		         Bind->HasAnyFunctionFlags(FUNC_BlueprintCallable) && Result && Result->PropertyClass == Node.SlotType);
		const auto* Changed = FindFProperty<FDelegateProperty>(Bind, TEXT("OnChanged"));
		const auto* Simple = FindFProperty<FDelegateProperty>(Bind, TEXT("OnChangedSimple"));
		const auto* Input =
		    Changed ? FindFProperty<FObjectProperty>(Changed->SignatureFunction, TEXT("Slot")) : nullptr;
		TestTrue(TEXT("Callback pins agree with the returned slot type"),
		         Input && Input->PropertyClass == Node.SlotType && Simple && Simple->SignatureFunction->NumParms == 0);
	}

	// Execute the reflected thunks exactly as an unconnected Blueprint callback
	// would. Parameter storage is local to each invocation.
	FTestWorld World(true);
	auto* Image = NewObject<UImage>(&World.Get());
	auto* Icon = NewObject<UTexture2D>();
	Image->SetBrushResourceObject(Icon);
	UFunction* Bind = Library->FindFunctionByName(TEXT("BindBrushTextureContentSlot"));
	FStructOnScope Args(Bind);
	auto* Target = FindFProperty<FObjectProperty>(Bind, TEXT("Target"));
	auto* Key = FindFProperty<FNameProperty>(Bind, TEXT("SlotId"));
	auto* Result = CastField<FObjectProperty>(Bind->GetReturnProperty());
	if (!TestTrue(TEXT("Typed binding pins"), Target && Key && Result))
	{
		return false;
	}
	Target->SetObjectPropertyValue_InContainer(Args.GetStructMemory(), Image);
	Key->SetPropertyValue_InContainer(Args.GetStructMemory(), FName(TEXT("UI/Icon")));
	Library->GetDefaultObject()->ProcessEvent(Bind, Args.GetStructMemory());
	auto* Slot = Cast<UModTexture2DContentSlot>(Result->GetObjectPropertyValue_InContainer(Args.GetStructMemory()));
	if (!TestNotNull(TEXT("Blueprint binding returned a live slot"), Slot))
	{
		return false;
	}
	auto* Read = Slot->FindFunction(TEXT("GetDefault"));
	auto* Remove = Slot->FindFunction(TEXT("RemoveBind"));
	if (!TestTrue(TEXT("GetDefault and instance RemoveBind are callable"),
	              Read && Remove && !Remove->HasAnyFunctionFlags(FUNC_Static) && Remove->NumParms == 1))
	{
		return false;
	}
	FStructOnScope ReadArgs(Read);
	Slot->ProcessEvent(Read, ReadArgs.GetStructMemory());
	const auto* ReadResult = CastField<FObjectProperty>(Read->GetReturnProperty());
	TestTrue(TEXT("GetDefault returns a typed texture pin"),
	         ReadResult && ReadResult->PropertyClass == UTexture2D::StaticClass() &&
	             ReadResult->GetObjectPropertyValue_InContainer(ReadArgs.GetStructMemory()) == Icon);
	FStructOnScope RemoveArgs(Remove);
	Slot->ProcessEvent(Remove, RemoveArgs.GetStructMemory());
	return TestFalse(TEXT("Blueprint removal reaches the native binding"), Slot->IsBound());
}
} // namespace Mod::Tests
#endif
