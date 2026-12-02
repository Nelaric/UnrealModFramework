// Copyright (c) 2026 Nelaric Contributors
#if !WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "../../Infrastructure/Fixtures/PackageFailures.h"
namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FReliabilityTestsPackagesCooked,
                                  "Nelaric.TestSuite.Packaged.ReliabilityTests.Game.Packages",
                                  EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
void FReliabilityTestsPackagesCooked::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* S :
	     {TEXT("InvalidArchiveHeader"), TEXT("TruncatedArchive"), TEXT("InvalidManifest"), TEXT("InvalidIndex"),
	      TEXT("InvalidPayloadDigest"), TEXT("UnsupportedArchiveVersion"), TEXT("IncompatibleEngine"),
	      TEXT("IncompatiblePlatform"), TEXT("IncompatibleArchitecture"), TEXT("IncompatibleContract"),
	      TEXT("InvalidCookReceipt"), TEXT("UntrustedArchive"), TEXT("InvalidPackageRoot"), TEXT("CorruptedCache"),
	      TEXT("CacheExtractionFailure"), TEXT("ResourceLimit"), TEXT("PackageUnloadWithReference")})
	{
		Names.Add(S);
		Commands.Add(S);
	}
}
bool FReliabilityTestsPackagesCooked::RunTest(const FString& Case)
{
	return Packages::Failure(*this, Case);
}
} // namespace Mod::Tests
#endif
