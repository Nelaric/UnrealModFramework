// Copyright (c) 2026 Nelaric Contributors
#pragma once
#include "Packages.h"
#include "ModTestPatchObjects.h"
namespace Mod::Tests::Packages
{
inline bool Content(FAutomationTestBase& T, const FString& Case)
{
	FCandidates C;
	if (!C.Read(T) || !C.Mount(T))
		return false;
	FTestWorld W(true);
	auto* E = W.Get().GetSubsystem<UModExtensionSubsystem>();
	if (!E)
		return false;
	auto P = C.WorldPolicy();
	FString Error;
	const FName Slot(TEXT("testsuite.classes")), Anchor(TEXT("testsuite.anchor")), DataId(TEXT("score"));
	if (Case.StartsWith(TEXT("Content")))
	{
		Extension::FContentSlot S;
		S.AssetType = UClass::StaticClass();
		S.bAllowReplace = true;
		S.bAllowReplaceProvided = true;
		S.bAllowDisable = true;
		S.bRequired = false;
		S.bLoadOnDemand = true;
		S.Defaults.Add(TEXT("base"), FSoftObjectPath(AActor::StaticClass()));
		S.Defaults.Add(TEXT("off"), FSoftObjectPath(AActor::StaticClass()));
		S.Fallback = FSoftObjectPath(AActor::StaticClass());
		S.ValidateAsset = [](const UObject& O) { return !O.GetName().Contains(TEXT("Reject")); };
		if (!T.TestTrue(TEXT("Define host content policy"), E->DefineContentSlot(Slot, MoveTemp(S))))
			return false;
		if (Case == TEXT("ContentPriority"))
			P.ContentWinners.Add({Slot, TEXT("base")}, TEXT("rival"));
		if (Case == TEXT("ContentPriorityConflict"))
			T.AddExpectedError(TEXT("Content conflict at"), EAutomationExpectedErrorFlags::Contains, 1);
		bool Ready = E->Prepare(MoveTemp(P), Error);
		if (Case == TEXT("ContentPriorityConflict"))
			return T.TestTrue(TEXT("Equal candidates close the gate and identify the disputed slot"),
			                  !Ready && !E->IsReady() && Error.Contains(TEXT("conflict")) &&
			                      Error.Contains(TEXT("base")) &&
			                      E->ResolveContent(Slot, TEXT("base")).Status == Extension::EContentStatus::Missing);
		if (!Ready)
		{
			T.AddError(Error);
			return false;
		}
		FName Key = Case == TEXT("ContentProvide")    ? TEXT("new")
		            : Case == TEXT("ContentDisable")  ? TEXT("off")
		            : Case == TEXT("ContentFallback") ? TEXT("invalid")
		                                              : TEXT("base");
		auto V = E->ResolveContent(Slot, Key);
		if (Case == TEXT("ContentDisable"))
			return T.TestTrue(TEXT("Selected disable removes slot value"),
			                  V.Status == Extension::EContentStatus::Disabled && V.Path.IsNull());
		if (Case == TEXT("ContentFallback"))
			return T.TestTrue(TEXT("Failed optional winner returned actual base fallback"),
			                  V.bUsedFallback && V.Path == FSoftObjectPath(AActor::StaticClass()) &&
			                      V.Status == Extension::EContentStatus::Available);
		const FString Owner = Case == TEXT("ContentPriority")  ? TEXT("rival")
		                      : Case == TEXT("ContentReplace") ? TEXT("overlay")
		                                                       : TEXT("catalog");
		return T.TestTrue(TEXT("Resolution loads the selected owner's cooked class"),
		                  V.Status == Extension::EContentStatus::Available && V.ModId == Owner &&
		                      V.Path.ToString().StartsWith(TEXT("/") + Owner + TEXT("/"), ESearchCase::IgnoreCase) &&
		                      V.Path.TryLoad() != nullptr);
	}
	auto* Parent = W.Get().SpawnActor<AActor>();
	if (!Parent)
		return false;
	auto* Root = NewObject<USceneComponent>(Parent);
	Parent->SetRootComponent(Root);
	Root->RegisterComponent();
	Extension::FPatchAnchorRules Rules;
	Rules.Attachment = Root;
	Rules.DataAssetType = UDataAsset::StaticClass();
	const FTransform At(FVector(13, 21, 34));
	auto Activate = [&] { return E->RegisterAnchor(Anchor, *W.Get().PersistentLevel, At, TEXT("TestPatch"), Rules); };
	if (!T.TestTrue(TEXT("Register authorized anchor"), Activate()))
		return false;
	auto Effects = [&]()
	{
		TArray<UObject*> Out;
		for (TActorIterator<AActor> I(&W.Get()); I; ++I)
		{
			if (E->GetPatchOrigin(**I).IsSet())
				Out.Add(*I);
			TInlineComponentArray<USceneComponent*> Components(*I);
			for (auto* X : Components)
				if (E->GetPatchOrigin(*X).IsSet())
					Out.Add(X);
		}
		return Out;
	};
	if (Case == TEXT("PatchDependencyFailure"))
		T.AddExpectedError(TEXT("missing Patch dependency unavailable"), EAutomationExpectedErrorFlags::Contains, 1);
	if (Case == TEXT("PatchRollback"))
		T.AddExpectedError(TEXT("incompatible Patch service testsuite.incompatible"),
		                   EAutomationExpectedErrorFlags::Contains, 0);
	bool Ready = E->Prepare(MoveTemp(P), Error);
	if (Case == TEXT("PatchDependencyFailure") || Case == TEXT("PatchRollback"))
	{
		const bool Dependency = Case == TEXT("PatchDependencyFailure");
		if (!Dependency)
		{
			TArray<FString> Evidence;
			FFileHelper::LoadFileToStringArray(Evidence, *Env(TEXT("UMF_TEST_PATCH_TRACE")));
			TArray<FString> Spawned, Destroyed;
			for (const auto& Row : Evidence)
			{
				if (Row.StartsWith(TEXT("spawn ")))
					Spawned.Add(Row.Mid(6));
				if (Row.StartsWith(TEXT("destroy ")))
					Destroyed.Add(Row.Mid(8));
			}
			Spawned.Sort();
			Destroyed.Sort();
			T.TestTrue(TEXT("Both earlier spawns occurred and both actual Actors were destroyed during rollback"),
			           Spawned.Num() == 2 && Spawned == Destroyed);
		}
		return T.TestTrue(TEXT("Required patch failed with its identity, released prior effects and closed gameplay"),
		                  !Ready && !E->IsReady() &&
		                      Error.Contains(Dependency ? TEXT("missing Patch dependency unavailable")
		                                                : TEXT("incompatible Patch service testsuite.incompatible")) &&
		                      Effects().IsEmpty() && !E->ResolvePatchData(Anchor, DataId).Asset.IsValid());
	}
	if (!Ready)
	{
		T.AddError(Error);
		return false;
	}
	auto Active = Effects();
	auto Data = E->ResolvePatchData(Anchor, DataId);
	int32 Actors = 0, Components = 0;
	uint64 Generation = 0;
	for (auto* O : Active)
	{
		auto Origin = E->GetPatchOrigin(*O);
		T.TestTrue(TEXT("Host reports actual cooked revision and anchor"),
		           Origin.IsSet() && Origin->ModId == TEXT("patch") &&
		               Origin->Revision == Env(TEXT("UMF_TEST_HASH_PATCH")) && Origin->Anchor == Anchor);
		if (!Origin.IsSet())
			return false;
		Generation = Origin->AnchorGeneration;
		if (auto* A = Cast<AActor>(O))
		{
			++Actors;
			T.TestTrue(TEXT("Host anchor transform used"), A->GetActorLocation().Equals(At.GetLocation()));
		}
		if (auto* SC = Cast<USceneComponent>(O))
		{
			++Components;
			T.TestEqual(TEXT("Component attached to host-approved parent"), SC->GetAttachParent(), Root);
		}
	}
	T.TestEqual(TEXT("One spawned patch actor"), Actors, 1);
	T.TestEqual(TEXT("One attached patch component"), Components, 1);
	T.TestTrue(TEXT("Data patch loaded real asset with matching provenance"),
	           Data.Asset.IsValid() && Data.Origin.ModId == TEXT("patch") &&
	               Data.Origin.AnchorGeneration == Generation);
	const auto* Score = Cast<UModTestPatchData>(Data.Asset.Get());
	T.TestTrue(TEXT("Cooked data contains authored value"), Score && Score->Score == 37);
	if (Case == TEXT("PatchDuplicateApplication"))
	{
		T.TestFalse(TEXT("Duplicate anchor activation refused"), Activate());
		return T.TestEqual(TEXT("Refusal did not duplicate its effects"), Effects().Num(), Active.Num());
	}
	if (Case == TEXT("WorldPatchRemoval") || Case == TEXT("WorldPatchReactivation"))
	{
		E->RemoveAnchor(Anchor, *W.Get().PersistentLevel);
		T.TestTrue(TEXT("Anchor removal releases actor, component and data"),
		           Effects().IsEmpty() && !E->ResolvePatchData(Anchor, DataId).Asset.IsValid());
		if (Case == TEXT("WorldPatchReactivation"))
		{
			if (!Activate())
				return false;
			auto Next = E->ResolvePatchData(Anchor, DataId);
			T.TestTrue(TEXT("Exactly one fresh set with new generation"),
			           Next.Asset.IsValid() && Next.Origin.AnchorGeneration > Generation &&
			               Effects().Num() == Active.Num());
		}
	}
	return !T.HasAnyErrors();
}
} // namespace Mod::Tests::Packages
