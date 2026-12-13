// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../Fixtures/Dispatch.h"
#include "ModExtensionWorld.h"

namespace Mod::Tests
{
namespace
{
void DescribeTestPolicies(TArray<Extension::FDefinition>& Out)
{
	using namespace Extension;
	auto& H = Out.AddDefaulted_GetRef();
	H.Id = TestHook;
	H.Kind = EKind::Hook;
	H.Scalar = EScalar::Int32;
	H.Version = TEXT("1.0.0");
	H.Signature = TEXT("testsuite-int-hook");
	H.bPre = H.bOn = H.bPost = true;
	H.Permission = TestHook;
	H.Operations = EOp::ModifyInputs | EOp::ModifyResult | EOp::Cancel | EOp::Wrap | EOp::Replace;
	H.ModifyInputsPermission = FName(TestHook.ToString() + TEXT(".ModifyInputs"));
	H.CancelPermission = FName(TestHook.ToString() + TEXT(".Cancel"));
	H.ModifyResultPermission = FName(TestHook.ToString() + TEXT(".ModifyResult"));
	for (FName Id : {ImmediateEvent, SecuredEvent, ObjectEvent, QueuedObjectEvent})
	{
		auto& E = Out.AddDefaulted_GetRef();
		E.Id = Id;
		E.Version = TEXT("1.0.0");
		E.Signature = TEXT("testsuite-event");
		E.Scalar = EScalar::Int32;
		E.bImmediateUnsubscribe = Id == ImmediateEvent;
		if (Id == SecuredEvent)
		{
			E.Permission = TEXT("SubscribeTest");
			E.PublishPermission = TEXT("PublishTest");
		}
		if (Id == ObjectEvent || Id == QueuedObjectEvent)
		{
			E.Scalar = EScalar::Projected;
			E.Payload.Object = FSoftClassPath(AModTestActor::StaticClass());
			E.Payload.TypeId = FActorType::TypeId();
			E.Payload.Signature = FActorType::Signature;
			E.bQueued = Id == QueuedObjectEvent;
		}
	}
}
Extension::FGeneratedRegistration Registration(&DescribeTestPolicies);
} // namespace
bool FDispatch::Open(FAutomationTestBase& Test, FName AdditionalHook)
{
	Extension::FWorldPolicy Policy;
	TSet<FName> Grants{TEXT("TestWrite"), TEXT("SubscribeTest"), TEXT("PublishTest"), ActorHook, TestHook};
	if (!AdditionalHook.IsNone())
	{
		Grants.Add(AdditionalHook);
	}
	Grants.Add(TEXT("hook/00000000000000000000000000000015"));
	Grants.Add(TEXT("hook/00000000000000000000000000000015.ModifyInputs"));
	for (FName Id : {TestHook, ActorHook, FName(TEXT("hook/ue.common.modtestactor/apply-delta"))})
	{
		Grants.Add(Id);
		for (const TCHAR* S :
		     {TEXT(".ModifyInputs"), TEXT(".Cancel"), TEXT(".Replace"), TEXT(".Wrap"), TEXT(".ModifyResult")})
			Grants.Add(FName(Id.ToString() + S));
	}
	Policy.Grants.Add(TEXT("a"), Grants);
	Policy.Grants.Add(TEXT("b"), Grants);
	Policy.Grants.Add(TEXT("denied"), {});
	Policy.Grants.Add(TEXT("observer"), {TestHook});
	Bus = ReadyExtensions(Test, World, MoveTemp(Policy));
	if (!Bus)
		return false;
	Actor = World.Get().SpawnActor<AModTestActor>();
	if (!Test.TestNotNull(TEXT("Spawn exported Actor"), Actor))
		return false;
	Actor->DispatchBeginPlay();
	TArray<Extension::FDefinition> Definitions;
	Extension::FGeneratedRegistration::DescribeAll(Definitions);
	for (const auto& D : Definitions)
		Signatures.Add(D.Id, D.Signature);
	Extension::FEndpoint Probe;
	if (!Test.TestTrue(TEXT("Resolve the real World channel"),
	                   Bus->EmitScalar(*Actor, ActorEvent, Probe, int32{0}) == EErr::None))
		return false;
	auto State = Probe.State.Pin();
	if (!Test.TestTrue(TEXT("World endpoint exists"), State.IsValid()))
		return false;
	// Supply the ownership records at the subsystem's admission boundary. These are component tests.
	// Nothing is inserted into ModLoader. Package discovery, mounting and lifecycle use separate cooked tests.
	auto Participant = [&](const TCHAR* Name)
	{
		auto* Owner = NewObject<UModTestParticipant>(World.GetGameInstance());
		UModInstance::SetExtensionWorld(*Owner, World.Get(), Name);
		auto Descriptor = MakeShared<Loader::FMountedPackage>();
		Descriptor->ModId = Name;
		Descriptor->Extensions.bDeclared = true;
		for (const auto& Definition : Definitions)
		{
			Descriptor->Extensions.Contracts.Add({Definition.Id, Definition.Signature});
		}
		int32 Index = State->Mods.AddDefaulted();
		auto& Slot = State->Mods[Index];
		Slot.Package = Descriptor;
		auto& Receiver = Slot.Receivers.AddDefaulted_GetRef();
		Receiver.Owner.Reset(Owner);
		Receiver.Info.InstanceId = static_cast<uint64>(Index) + 1;
		State->Instances.Add(FObjectKey(Owner), Index);
		return Owner;
	};
	A = Participant(TEXT("a"));
	B = Participant(TEXT("b"));
	Denied = Participant(TEXT("denied"));
	Observer = Participant(TEXT("observer"));
	return true;
}
Extension::THookResult<int32> FDispatch::Call(int32 Value, FName Id)
{
	return Bus->InvokeScalar<int32>(
	    *Actor, Id, HookEndpoint, Value,
	    [&](int32 V) -> FCore
	    {
		    ++Cores;
		    if (bTraceCore)
			    Trace.Add(FString::Printf(TEXT("core:%d"), V));
		    return {Actor->NativeChange(V), EErr::None, true};
	    },
	    [](int32) { return true; }, [](int32) { return true; });
}
} // namespace Mod::Tests
#endif
