// Copyright (c) 2026 Nelaric Contributors
#if !WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/PackageContent.h"
namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FFunctionalTestsContentCooked,
                                  "Nelaric.TestSuite.Packaged.FunctionalTests.Game.Content",
                                  EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
void FFunctionalTestsContentCooked::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* S :
	     {TEXT("ContentProvide"), TEXT("ContentReplace"), TEXT("ContentDisable"), TEXT("ContentPriority"),
	      TEXT("ContentFallback"), TEXT("WorldPatchActor"), TEXT("WorldPatchComponent"), TEXT("WorldPatchData"),
	      TEXT("WorldPatchRemoval"), TEXT("WorldPatchReactivation")})
	{
		Names.Add(S);
		Commands.Add(S);
	}
}
bool FFunctionalTestsContentCooked::RunTest(const FString& Case)
{
	return Packages::Content(*this, Case);
}
} // namespace Mod::Tests
#endif
