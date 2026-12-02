// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Actor.h"
#include "ModTestSave.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FIntegrationTestsHostHostCases, "Nelaric.TestSuite.Host.IntegrationTests.Editor.Host",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FIntegrationTestsHostHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("RegistryProviderBinding"), TEXT("HostSubsystem"), TEXT("WorldExtensionSubsystem"),
	                          TEXT("NativeContextBridge"), TEXT("SessionInitialization")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FIntegrationTestsHostHostCases::RunTest(const FString& Case)
{

	FActorFixture F;
	if (!F.Open(*this))
		return false;
	auto& W = F.World.Get();
	if (Case == TEXT("WorldExtensionSubsystem") || Case == TEXT("SessionInitialization"))
	{
		auto* E = W.GetSubsystem<UModExtensionSubsystem>();
		if (!TestNotNull(TEXT("World subsystem installed"), E))
			return false;
		TestFalse(TEXT("Session starts unprepared"), E->IsReady());
		int32 Prepared = 0;
		Extension::FWorldPolicy Policy;
		Policy.ValidatePreparation = [&](FString&)
		{
			++Prepared;
			return !E->IsReady();
		};
		if (!ReadyExtensions(*this, F.World, MoveTemp(Policy)))
			return false;
		TestEqual(TEXT("Preparation callback once"), Prepared, 1);
		TestFalse(TEXT("Active World retains its session"), F.Host->EndExtensionSession());
		TestTrue(TEXT("World publishes its session digest"), E->GetGameplayDigest().Len() == 64);
		E->Stop();
		if (!TestTrue(TEXT("Session releases after last World"), F.Host->EndExtensionSession()))
			return false;
		if (Case == TEXT("SessionInitialization"))
		{
			FTestWorld Next;
			Next.Get().SetGameInstance(F.World.GetGameInstance());
			auto* New = ReadyExtensions(*this, Next);
			return TestTrue(TEXT("Same GameInstance can admit a fresh session after draining"),
			                New && New != E && New->IsReady() && !F.Host->EndExtensionSession());
		}
		return TestFalse(TEXT("Stopped World no longer admits gameplay"), E->IsReady());
	}
	FNativeActor N;
	if (!N.Open(*this, F))
		return false;
	int32 V = 0;
	TestEqual(TEXT("Native context reaches real generated actor"),
	          N.Table.A_514f2238acf78973(N.Caller.Native.Context, N.Caller.Object, 9, &V), MOD_ERROR_NONE);
	TestEqual(TEXT("Native call result"), V, 109);
	TestEqual(TEXT("Real actor changed"), F.Actor->GetValue(), 109);
	if (Case == TEXT("NativeContextBridge"))
	{
		ExpectError(*this, TEXT("Close native context"), API::FNativeAccess::Close(N.Caller.Native.Context),
		            API::EError::None);
		TestEqual(TEXT("Released context cannot invoke"),
		          N.Table.A_55427dfbcf82c1d4(N.Caller.Native.Context, N.Caller.Object, &V), MOD_ERROR_BINDINGEXPIRED);
	}
	else if (Case == TEXT("HostSubsystem"))
	{
		TestEqual(TEXT("Host subsystem belongs to the owning game instance"), F.Host->GetGameInstance(),
		          F.World.GetGameInstance());
		FTestWorld Foreign(true);
		ExpectError(*this, TEXT("Refuse World owned by a different GameInstance"),
		            F.Host->FindOrOpenWorldScope(&Foreign.Get()), API::EError::ScopeMismatch);
		API::FWorldCaller Second;
		if (!Take(*this, TEXT("Original World remains usable"),
		          F.Host->OpenWorldCaller(&W, FFixtureTraits::TypeId(), FFixtureTraits::Signature, {}), Second))
			return false;
		TestNotEqual(TEXT("Independent caller identities"), Second.Native.Context, N.Caller.Native.Context);
	}
	else
	{
		auto View = F.View();
		if (!View.IsSuccess())
			return false;
		F.Provider.Reset();
		ExpectError(*this, TEXT("Provider removal observed by generated view"), View.GetValue().GetValue(),
		            API::EError::BindingExpired);
	}
	return !HasAnyErrors();
}
} // namespace Mod::Tests
#endif
