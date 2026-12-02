// Copyright (c) 2026 Nelaric Contributors
#if !WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/PackageContent.h"
namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FReliabilityTestsContentCooked,
                                  "Nelaric.TestSuite.Packaged.ReliabilityTests.Game.Content",
                                  EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
void FReliabilityTestsContentCooked::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* S : {TEXT("ContentPriorityConflict"), TEXT("PatchDependencyFailure"),
	                       TEXT("PatchDuplicateApplication"), TEXT("PatchRollback")})
	{
		Names.Add(S);
		Commands.Add(S);
	}
}
bool FReliabilityTestsContentCooked::RunTest(const FString& Case)
{
	return Packages::Content(*this, Case);
}
} // namespace Mod::Tests
#endif
