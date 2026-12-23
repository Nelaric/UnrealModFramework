// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "ModAssetReference.h"

namespace Mod::Tests
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScriptAssetReferenceTest,
                                 "Nelaric.TestSuite.Runtime.UnitTests.Editor.Packages.ScriptAssetReferences",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FScriptAssetReferenceTest::RunTest(const FString&)
{
	FAssetReferences References;
	const FString Owner = TEXT("cpp:UWeapon");
	const FString Icon = TEXT("/Game/UI/T_Icon.T_Icon");
	const FString Mesh = TEXT("/Game/Weapons/SM_Sword.SM_Sword");
	const FString Actor = TEXT("/Game/Weapons/BP_Sword.BP_Sword");
	const FString FX = TEXT("/Game/FX/BP_Fire.BP_Fire");
	TestTrue(TEXT("Copied hard object"),
	         References.Add(
	             {TEXT("/Script/Engine.Texture2D'/Game/UI/T_Icon.T_Icon'"), {}, TEXT("Texture2D"), {}, false, false}));
	TestTrue(TEXT("Repeated declaration"), References.Add({Icon, {}, TEXT("Texture2D"), {}, false, false}));
	TestTrue(TEXT("Soft object"), References.Add({Mesh, {}, TEXT("StaticMesh"), {}, false, true}));
	TestTrue(TEXT("Hard class"), References.Add({Actor + TEXT("_C"), {}, TEXT("Actor"), Owner, true, false}));
	TestTrue(TEXT("Soft class"), References.Add({FX, {}, TEXT("Actor"), Owner, true, true}));
	TestTrue(TEXT("Same target via a soft declaration"),
	         References.Add({Icon, {}, TEXT("Texture2D"), Owner, false, true}));
	TestEqual(TEXT("Only identical declarations coalesce"), References.Entries.Num(), 5);

	TSet<FName> Packages;
	References.AppendRoots(Packages);
	TestEqual(TEXT("Both policies contribute unique packages"), Packages.Num(), 4);
	TestTrue(TEXT("Include soft object and class dependencies"),
	         Packages.Contains(TEXT("/Game/Weapons/SM_Sword")) && Packages.Contains(TEXT("/Game/FX/BP_Fire")));

	TArray<FString> Loaded;
	auto Record = [&](const FAssetReference& Ref)
	{
		Loaded.Add(Ref.Source);
		return true;
	};
	TestTrue(TEXT("Start session"), References.LoadHard({}, Record));
	TestTrue(TEXT("Only shared hard object loaded"), Loaded == TArray<FString>{Icon});
	TestTrue(TEXT("Activate unrelated behavior"), References.LoadHard(TEXT("cpp:UOther"), Record));
	TestEqual(TEXT("Unrelated owner loads nothing"), Loaded.Num(), 1);
	TestTrue(TEXT("Activate weapon"), References.LoadHard(Owner, Record));
	TestTrue(TEXT("Only the hard class joins the shared icon"), Loaded == TArray<FString>({Icon, Actor}));
	return TestFalse(TEXT("Propagate hard load failure"),
	                 References.LoadHard(Owner, [](const FAssetReference&) { return false; }));
}
} // namespace Mod::Tests
#endif
