// Copyright (c) 2026 Nelaric Contributors
#include "ZeroConfigExports.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && !MOD_API_BOOTSTRAP
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ModExtensionSubsystem.h"
#include "ModHookTestWorld.h"
#include "ModInstance.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FZeroConfigHookTest, "Nelaric.ZeroConfigHost.HookDispatch",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FZeroConfigHookTest::RunTest(const FString&)
{
	using namespace Mod::Extension;
	const FName HookId(TEXT("hook/ue.zeroconfighost.zeroconfigexports/change-count"));
	TArray<FDefinition> Definitions;
	FGeneratedRegistration::DescribeAll(Definitions);
	const FDefinition* Hook =
	    Definitions.FindByPredicate([HookId](const FDefinition& Entry) { return Entry.Id == HookId; });
	if (!TestNotNull(TEXT("The unqualified Hook macro generated a binding"), Hook))
	{
		return false;
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	UWorld* OtherWorld = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT
	{
		OtherWorld->DestroyWorld(false);
		World->DestroyWorld(false);
	};
	auto* Counter = World->GetSubsystem<UZeroConfigExports>();
	auto* OtherCounter = OtherWorld->GetSubsystem<UZeroConfigExports>();
	if (!TestNotNull(TEXT("Counter in the first World"), Counter) ||
	    !TestNotNull(TEXT("Counter in the second World"), OtherCounter))
	{
		return false;
	}
	return Mod::Tests::FHookTestWorld::Run(
	    *World, {*Hook}, {Hook->Permission, FName(HookId.ToString() + TEXT(".Replace"))},
	    [&](UModExtensionSubsystem& Extensions, UModInstance& Owner)
	    {
		    FHandler Handler;
		    Handler.Target = &Owner;
		    Handler.Key = TEXT("ReplaceCounter");
		    Handler.Stage = EStage::On;
		    Handler.Operations = EOperation::Replace;
		    THandlerCalls<int32> Calls;
		    Calls.Replace = [](int32) { return TCoreResult<int32>{42, Mod::API::EError::None, true}; };
		    Handler.SetCalls(MoveTemp(Calls));
		    const auto Token = Extensions.Register(Owner, HookId, Hook->Signature, MoveTemp(Handler));
		    if (!TestTrue(TEXT("Admitted World handler registers"), Token.IsSuccess()))
		    {
			    return false;
		    }
		    TestEqual(TEXT("The generated Hook dispatches the replacement"), Counter->ChangeCount(2), 42);
		    TestEqual(TEXT("The original body was bypassed"), Counter->GetCount(), 0);
		    TestEqual(TEXT("The second World runs its own original body"), OtherCounter->ChangeCount(2), 2);
		    return true;
	    });
}
#endif
