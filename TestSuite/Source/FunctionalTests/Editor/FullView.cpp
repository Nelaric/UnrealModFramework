// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "ModTestRegistry.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FFunctionalTestsAPIRuntimeCases,
                                  "Nelaric.TestSuite.Runtime.FunctionalTests.Editor.API",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FFunctionalTestsAPIRuntimeCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("APIFullView")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FFunctionalTestsAPIRuntimeCases::RunTest(const FString& Case)
{

	FTestRegistry F;
	if (!F.Open(*this, {TEXT("TestWrite"), TEXT("FullView.testsuite.full")}))
		return false;
	const FName Full(TEXT("testsuite.full"));
	auto D = FTestRegistry::Describe(Full);
	D.bFullView = true;
	API::FRegistration Type;
	if (!Take(*this, TEXT("Register FullView descriptor"), F.Registry.RegisterType(MoveTemp(D)), Type))
		return false;
	auto Project = [&](const auto& B, bool RO)
	{ return API::FHostAccess::ProjectObject(B, F.Object.Get(), Full, FTestRegistry::Signature, RO); };
	API::FObjectBinding Read, Borrow, Mutable;
	if (!Take(*this, TEXT("Project read-only FullView"), Project(F.Binding, true), Read) ||
	    !Take(*this, TEXT("Reproject without widening authority"), Project(Read, false), Borrow) ||
	    !Take(*this, TEXT("Grant a mutable FullView"), Project(F.Binding, false), Mutable))
		return false;
	const FName Required[] = {TEXT("TestWrite"), TEXT("FullView.testsuite.full")},
	            Other[] = {TEXT("Other"), TEXT("FullView.testsuite.full")};
	auto Enter = [&](const auto& B, TConstArrayView<FName> Perm, bool Write)
	{ return API::FHostAccess::Enter(B, Full, API::EScope::World, Perm, Write); };
	ExpectError(*this, TEXT("Mutable scope with permission may call"), Enter(Mutable, Required, true),
	            API::EError::None);
	ExpectError(*this, TEXT("FullView respects exact permission"), Enter(Mutable, Other, true),
	            API::EError::PermissionDenied);
	API::FCaller Limited;
	API::FObjectBinding Source, Selected;
	if (!Take(*this, TEXT("Caller granted the API permission alone"),
	          F.Registry.CreateCaller(F.Scope, {TEXT("TestWrite")}), Limited) ||
	    !Take(*this, TEXT("Bind source as limited caller"), F.Registry.BindProvider(F.TypeId(), F.Signature, Limited),
	          Source) ||
	    !Take(*this, TEXT("Project the selected type"), Project(Source, false), Selected))
		return false;
	ExpectError(*this, TEXT("FullView type grant is separately required"), Enter(Selected, Required, true),
	            API::EError::PermissionDenied);
	ExpectError(*this, TEXT("Read-only FullView stays read-only through reprojection"), Enter(Borrow, Required, true),
	            API::EError::ReadOnly);
	Type.Reset();
	return ExpectError(*this, TEXT("Revoking the type invalidates previously projected view"),
	                   Enter(Mutable, Required, false), API::EError::BindingExpired);
}
} // namespace Mod::Tests
#endif
