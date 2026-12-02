// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestActor.h")
#include "Modules/ModuleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/Paths.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FIntegrationTestsSDKHostCases, "Nelaric.TestSuite.Host.IntegrationTests.Editor.SDK",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FIntegrationTestsSDKHostCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("ActiveEditorValidation")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FIntegrationTestsSDKHostCases::RunTest(const FString& Case)
{

	TArray<FString> Rows;
	for (FName Id : {FName(TEXT("BlueprintIntegration")), FName(TEXT("ModAPI")), FName(TEXT("Common"))})
	{
		FModuleStatus M;
		if (!TestTrue(TEXT("Running Editor module present"), FModuleManager::Get().QueryModule(Id, M) && M.bIsLoaded))
			return false;
		if (!TestTrue(TEXT("Live Editor image exists"), IFileManager::Get().FileExists(*M.FilePath)))
			return false;
		Rows.Add(Id.ToString() + TEXT("\t") + FPaths::ConvertRelativePathToFull(M.FilePath));
	}
	return TestTrue(TEXT("Write identities observed in the live Editor"),
	                FFileHelper::SaveStringArrayToFile(
	                    Rows, *FPlatformMisc::GetEnvironmentVariable(TEXT("UMF_TEST_ACTIVE_MODULES")),
	                    FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
}
} // namespace Mod::Tests
#endif
