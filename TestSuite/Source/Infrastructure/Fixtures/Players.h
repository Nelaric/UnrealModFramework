// Copyright (c) 2026 Nelaric Contributors
/** @file Players.h
 * @brief Provides fixtures for player-scoped integration tests.
 * @details Part of the TestSuite integration infrastructure.
 */
#pragma once
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "ModAPIHostSubsystem.h"
#include "ModTestPlayerService.h"
#include "ModTestRegistry.h"
namespace Mod::Tests
{
/** @brief Returns the player case associated with the tests.
 * @param T Automation test base supplied to the tests.
 * @param Case Case supplied for the current operation.
 * @return Whether the tests accepted the requested operation.
 */
inline bool PlayerCase(FAutomationTestBase& T, const FString& Case)
{
	FTestWorld W(true);
	W.Get().InitializeActorsForPlay(FURL());
	auto* GI = W.GetGameInstance();
	auto& WC = GEngine->GetWorldContextFromWorldChecked(&W.Get());
	TStrongObjectPtr<UGameViewportClient> Viewport(NewObject<UGameViewportClient>(GEngine));
	WC.GameViewport = Viewport.Get();
	Viewport->Init(WC, GI, false);
	auto* Host = GI->GetSubsystem<UModAPIHostSubsystem>();
	if (!T.TestNotNull(TEXT("GameInstance host"), Host) || !Host->GetRegistry())
		return false;
	const FName Id(TEXT("testsuite.player"));
	auto D = FTestRegistry::Describe(Id);
	D.Scope = API::EScope::Player;
	D.Class = UModTestPlayerService::StaticClass();
	D.bLocalPlayerSubsystem = true;
	API::FRegistration Type;
	if (!Take(T, TEXT("Register player-scoped provider type"), Host->GetRegistry()->RegisterType(MoveTemp(D)), Type))
		return false;
	ULocalPlayer* P[2];
	API::FLocalPlayerCaller C[2];
	UObject* Actual[2] = {};
	for (int32 I = 0; I < 2; ++I)
	{
		P[I] = NewObject<ULocalPlayer>(GEngine);
		GI->AddLocalPlayer(P[I], FPlatformUserId::CreateFromInternalId(I));
		auto* Controller = W.Get().SpawnActor<APlayerController>();
		if (!T.TestNotNull(TEXT("Local player's controller in the test World"), Controller))
			return false;
		P[I]->SwitchController(Controller);
		if (!T.TestEqual(TEXT("World resolves the local player's controller"), P[I]->GetPlayerController(&W.Get()),
		                 Controller))
			return false;
		if (!Take(T, TEXT("Generated player scope and subsystem binding"),
		          Host->OpenLocalPlayer(P[I], Id, FTestRegistry::Signature, {}), C[I]) ||
		    !Take(T, TEXT("Resolve service on its own player"),
		          API::FHostAccess::Enter(C[I].Binding, Id, API::EScope::Player, {}, false), Actual[I]))
			return false;
		T.TestEqual(TEXT("Actual receiver belongs to the caller's local player"), Actual[I],
		            static_cast<UObject*>(P[I]->GetSubsystem<UModTestPlayerService>()));
	}
	T.TestNotEqual(TEXT("Each player owns its own service"), Actual[0], Actual[1]);
	if (Case == TEXT("CrossPlayerAccess"))
	{
		ExpectError(T, TEXT("Refuse publication into another local player's context"),
		            API::FNativeAccess::Publish(C[1].Native.Context, C[0].Binding), API::EError::ScopeMismatch);
		ExpectError(T, TEXT("Same player may publish"), API::FNativeAccess::Publish(C[0].Native.Context, C[0].Binding),
		            API::EError::None);
	}
	if (Case == TEXT("PlayerRemoval"))
	{
		GI->RemoveLocalPlayer(P[0]);
		ExpectError(T, TEXT("Removal delegate invalidated issued binding"),
		            C[0].Binding.ResolveCalls(Id, FTestRegistry::Signature), API::EError::BindingExpired);
		ExpectError(T, TEXT("Second player's binding survives"),
		            C[1].Binding.ResolveCalls(Id, FTestRegistry::Signature), API::EError::None);
	}
	else
		GI->RemoveLocalPlayer(P[0]);
	GI->RemoveLocalPlayer(P[1]);
	return !T.HasAnyErrors();
}
} // namespace Mod::Tests
