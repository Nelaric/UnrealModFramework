// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Actor.h"
#include "../../Infrastructure/Fixtures/Players.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FReliabilityTestsAPIHostCases, "Nelaric.TestSuite.Host.ReliabilityTests.Editor.API",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FReliabilityTestsAPIHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("CrossPlayerAccess"), TEXT("PermissionRevocation")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FReliabilityTestsAPIHostCases::RunTest(const FString& Case)
{

	if (Case == TEXT("CrossPlayerAccess"))
		return PlayerCase(*this, Case);
	FActorFixture F;
	if (!F.Open(*this))
		return false;
	auto V = F.View();
	if (!V.IsSuccess() || !V.GetValue().Increase(2).IsSuccess())
		return false;
	ExpectError(*this, TEXT("Revoke authorized caller"), F.Host->RevokeCaller(F.Caller), API::EError::None);
	ExpectError(*this, TEXT("Old view cannot reuse permission"), V.GetValue().Increase(8), API::EError::BindingExpired);
	if (!Take(*this, TEXT("Issue replacement without grant"), F.Host->GetRegistry()->CreateCaller(F.Scope, {}),
	          F.Caller))
		return false;
	auto Guest = F.View();
	if (!Guest.IsSuccess())
		return false;
	ExpectError(*this, TEXT("New view lacks write permission"), Guest.GetValue().Increase(4),
	            API::EError::PermissionDenied);
	return TestEqual(TEXT("Only authorized change persisted"), F.Actor->GetValue(), 102);
}
} // namespace Mod::Tests
#endif
