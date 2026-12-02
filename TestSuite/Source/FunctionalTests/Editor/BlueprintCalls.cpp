// Copyright (c) 2026 Nelaric Contributors
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS && !MOD_API_BOOTSTRAP && __has_include("ModTestBlueprintProbeReady.h")
#include "../../Infrastructure/Fixtures/Blueprint.h"

namespace Mod::Tests
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FFunctionalTestsBlueprintBlueprintCases,
                                  "Nelaric.TestSuite.Blueprint.FunctionalTests.Editor.Blueprint",
                                  EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
void FFunctionalTestsBlueprintBlueprintCases::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	for (const TCHAR* Name : {TEXT("BlueprintAPICall"), TEXT("BlueprintNativeAPI"), TEXT("NativeBlueprintAPI"),
	                          TEXT("BlueprintAPIOverride"), TEXT("BlueprintHook"), TEXT("BlueprintEvent"),
	                          TEXT("BlueprintError"), TEXT("BlueprintObjectView"), TEXT("BlueprintNativeConsistency")})
	{
		Names.Add(Name);
		Commands.Add(Name);
	}
}
bool FFunctionalTestsBlueprintBlueprintCases::RunTest(const FString& Case)
{

	FBlueprintFixture B;
	if (!B.Open(*this, Case == TEXT("BlueprintAPIOverride")))
		return false;
	int32 Out = 777;
	auto Call = [&](auto Fn, int32 V) { return Fn(B.Caller.Native.Context, B.Caller.Object, V, &Out); };
	if (Case == TEXT("BlueprintHook") || Case == TEXT("BlueprintEvent"))
	{
		auto& F = B.F;
		const FName H(TEXT("hook/00000000000000000000000000000015")), E(TEXT("event/00000000000000000000000000000016"));
		int32 Seen = 0, Pre = 0;
		auto A = F.Hook(
		    *F.A, TEXT("adjust"), EStage::Pre,
		    [&](int32 V) -> FDecision
		    {
			    ++Pre;
			    return {V + 4};
		    },
		    EOp::ModifyInputs, {}, H);
		auto S = F.Listen(*F.B, E, TEXT("capture"),
		                  [&](int32 V)
		                  {
			                  Seen += V;
			                  return EErr::None;
		                  });
		if (!ExpectError(*this, TEXT("Register Blueprint Hook"), A, EErr::None) ||
		    !ExpectError(*this, TEXT("Subscribe to Blueprint Event"), S, EErr::None))
			return false;
		TestEqual(TEXT("Invoke graph containing both export points"), Call(B.Table.A_63392848992e1a79, 8),
		          MOD_ERROR_NONE);
		TestEqual(TEXT("Connected hook changed the graph result"), Out, 12);
		TestEqual(TEXT("Hook ran once"), Pre, 1);
		TestEqual(TEXT("Event received the Hook output"), Seen, 12);
		F.Bus->Unregister(*F.B, S.GetValue());
		Call(B.Table.A_63392848992e1a79, 20);
		return TestEqual(TEXT("Disconnected listener stays silent"), Seen, 12);
	}
	if (Case == TEXT("BlueprintError"))
	{
		API::FWorldCaller Guest;
		if (!Take(*this, TEXT("Caller without BP permission"),
		          B.Host->OpenWorldCaller(&B.F.World.Get(), TEXT("testsuite.blueprint.probe"), *B.Signature, {}),
		          Guest))
			return false;
		TestEqual(TEXT("Permission failure crosses native ABI"),
		          B.Table.A_0261ac9636eb3b12(Guest.Native.Context, Guest.Object, 5, &Out), MOD_ERROR_PERMISSIONDENIED);
		TestEqual(TEXT("Failed output cleared"), Out, 0);
	}
	const bool Read = Case == TEXT("BlueprintNativeAPI") || Case == TEXT("BlueprintNativeConsistency");
	const bool Obj = Case == TEXT("BlueprintObjectView");
	const bool Child = Case == TEXT("BlueprintAPIOverride");
	for (int32 V : {17, -5})
	{
		auto Fn = Obj ? B.Table.A_b515434c2d8e5d34 : Read ? B.Table.A_5d745b22dcf44f53 : B.Table.A_0261ac9636eb3b12;
		TestEqual(TEXT("Native client invoked Blueprint graph"), Call(Fn, V), MOD_ERROR_NONE);
		TestEqual(TEXT("Actual graph output"), Out, Child ? 91 : Read || Obj ? B.F.Actor->GetValue() + V : V);
	}
	if (Case == TEXT("BlueprintNativeConsistency"))
	{
		auto* Host = B.Host;
		API::FWorldCaller Native;
		if (!Take(*this, TEXT("Open equivalent native provider"),
		          Host->OpenWorldCaller(&B.F.World.Get(), FActorType::TypeId(), FActorType::Signature, {}), Native))
			return false;
		auto Query = reinterpret_cast<decltype(&UMF_UnitTests_Common_GetHostAPIV1)>(
		    API::FNativeAccess::FindHostQuery(TEXT("Common"), TEXT("UMF_UnitTests_Common_GetHostAPIV1")));
		UMF_UnitTests_Common_FHostAPIV1 Table{};
		if (!Query ||
		    Query(UE_UMF_UNITTESTS_ABI_VERSION, sizeof(Table), UE_UMF_UNITTESTS_ABI_HASH, &Table) != MOD_ERROR_NONE)
			return false;
		for (int32 V : {0, 42, -17})
		{
			int32 Reference = 0;
			auto Status = Table.A_8a191e4ced4623d2(Native.Native.Context, Native.Object, V, &Reference);
			TestEqual(TEXT("Blueprint/native status parity"), Call(B.Table.A_5d745b22dcf44f53, V), Status);
			TestEqual(TEXT("Blueprint/native result parity"), Out, Reference);
		}
	}
	if (Case == TEXT("NativeBlueprintAPI"))
	{
		B.BP.Reset();
		TestEqual(TEXT("Revoking the Blueprint receiver also revokes its native token"),
		          Call(B.Table.A_0261ac9636eb3b12, 7), MOD_ERROR_BINDINGEXPIRED);
	}
	return !HasAnyErrors();
}
} // namespace Mod::Tests
#endif
