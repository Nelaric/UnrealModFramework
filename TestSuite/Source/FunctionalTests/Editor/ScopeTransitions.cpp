// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Actor.h"
#include "../../Infrastructure/Fixtures/Players.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FFunctionalTestsLifecycleHostCases,
                                  "Nelaric.TestSuite.Host.FunctionalTests.Editor.Lifecycle",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FFunctionalTestsLifecycleHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("GameInstanceIsolation"), TEXT("PlayerIsolation"), TEXT("PlayerRemoval"),
	                          TEXT("WorldTransition"), TEXT("CallerRevocation")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FFunctionalTestsLifecycleHostCases::RunTest(const FString& Case)
{

	if (Case.StartsWith(TEXT("Player")))
		return PlayerCase(*this, Case);
	FActorFixture F;
	FNativeActor N;
	if (!F.Open(*this) || !N.Open(*this, F))
		return false;
	if (Case == TEXT("CallerRevocation"))
	{
		auto V = F.View();
		if (!V.IsSuccess())
			return false;
		ExpectError(*this, TEXT("Revoke host caller"), F.Host->RevokeCaller(F.Caller), API::EError::None);
		ExpectError(*this, TEXT("All views of revoked caller expire"), V.GetValue().Increase(7),
		            API::EError::BindingExpired);
		int32 V2 = 0;
		TestEqual(TEXT("Separate native caller survives"),
		          N.Table.A_514f2238acf78973(N.Caller.Native.Context, N.Caller.Object, 1, &V2), MOD_ERROR_NONE);
		return TestEqual(TEXT("Only surviving caller wrote"), F.Actor->GetValue(), 101);
	}
	if (Case == TEXT("WorldTransition"))
	{
		FTestWorld Next;
		Next.Get().SetGameInstance(F.World.GetGameInstance());
		auto* A = Next.Get().SpawnActor<AModTestActor>();
		if (!A)
			return false;
		A->DispatchBeginPlay();
		auto Lease = F.Host->RegisterWorldProvider(FFixtureTraits::TypeId(), A);
		API::FWorldCaller New;
		auto Old = F.View();
		if (!Old.IsSuccess() || !Lease.IsSuccess() ||
		    !Take(*this, TEXT("Issue new caller in same GameInstance"),
		          F.Host->OpenWorldCaller(&Next.Get(), FFixtureTraits::TypeId(), FFixtureTraits::Signature,
		                                  {TEXT("TestWrite")}),
		          New))
			return false;
		F.World.Get().CleanupWorld(false, true, &Next.Get());
		ExpectError(*this, TEXT("World cleanup invalidates old binding"), Old.GetValue().GetValue(),
		            API::EError::BindingExpired);
		int32 Out = 0;
		TestEqual(TEXT("Surviving host dispatches into the new World"),
		          N.Table.A_514f2238acf78973(New.Native.Context, New.Object, 8, &Out), MOD_ERROR_NONE);
		return TestTrue(TEXT("Only new provider receives the post-transition call"),
		                Out == 108 && A->GetValue() == 108);
	}
	FActorFixture Other;
	if (!Other.Open(*this))
		return false;
	if (Case == TEXT("GameInstanceIsolation"))
	{
		TestNotEqual(TEXT("Separate GameInstance registries"), F.Host->GetRegistry(), Other.Host->GetRegistry());
		ExpectError(
		    *this, TEXT("Second GameInstance rejects foreign caller"),
		    Other.Host->GetRegistry()->BindProvider(FFixtureTraits::TypeId(), FFixtureTraits::Signature, F.Caller),
		    API::EError::BindingExpired);
	}
	auto Old = F.View();
	if (!Old.IsSuccess())
		return false;
	F.World.Close();
	ExpectError(*this, TEXT("Old World's view is revoked"), Old.GetValue().GetValue(), API::EError::BindingExpired);
	auto New = Other.View();
	if (!New.IsSuccess())
		return false;
	auto R = New.GetValue().Increase(8);
	return TestTrue(TEXT("New World receives independently committed operation"),
	                R.IsSuccess() && R.GetValue() == 108 && Other.Actor->GetValue() == 108);
}
} // namespace Mod::Tests
#endif
