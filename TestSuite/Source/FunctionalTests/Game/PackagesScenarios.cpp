// Copyright (c) 2026 Nelaric Contributors
#if !WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/Packages.h"
namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FFunctionalTestsPackagesCooked,
                                  "Nelaric.TestSuite.Packaged.FunctionalTests.Game.Packages",
                                  EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
void FFunctionalTestsPackagesCooked::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* S : {TEXT("ModDiscovery"), TEXT("ModLoading"), TEXT("ModDuplicateLoading"), TEXT("ModDependency"),
	                       TEXT("ModRegistration"), TEXT("ModBinding"), TEXT("ModAPIInvocation"),
	                       TEXT("ModHookRegistration"), TEXT("ModEventSubscription"), TEXT("CrossModService"),
	                       TEXT("ModBeforeUnload"), TEXT("ModUnload"), TEXT("ModIsolation")})
	{
		Names.Add(S);
		Commands.Add(S);
	}
}
bool FFunctionalTestsPackagesCooked::RunTest(const FString& Case)
{
	return Packages::Functional(*this, Case);
}
} // namespace Mod::Tests
#endif
