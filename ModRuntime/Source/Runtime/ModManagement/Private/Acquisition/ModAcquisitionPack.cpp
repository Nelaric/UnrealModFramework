// Copyright (c) 2026 Nelaric Contributors
/** @file ModAcquisitionPack.cpp
 * @brief Fetches missing pack releases before delegating selection and
 * activation to profiles.
 */
#include "ModAcquisitionSubsystem.h"
#include "Async/Async.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "ModDistributionSettings.h"
#include "ModManagementSubsystem.h"

namespace Mod::Management
{
/** @brief The profile importer owns the manifest schema. A second import
 * rechecks the actual installed set.
 */
struct FPackInstall : TSharedFromThis<FPackInstall>
{
	TWeakObjectPtr<UModAcquisitionSubsystem> Owner;
	TWeakObjectPtr<ULocalPlayer> Player;
	bool bServer = false;
	FGuid Id = FGuid::NewGuid();
	FString Document;
	FString Name;
	TArray<FModPackItem> Missing;
	int32 Next = 0;

	void Fail(const FString& Detail)
	{
		if (Owner.IsValid())
		{
			FModManagementResult Result;
			Result.Status = EModManagementStatus::InvalidPlan;
			Result.Message = Detail;
			Owner->OnModPackInstalled.Broadcast(Id, Result);
		}
	}

	void Apply(bool bAfterDownload)
	{
		if (!Owner.IsValid())
		{
			return;
		}
		auto* Manager = Owner->GetGameInstance()->GetSubsystem<UModManagementSubsystem>();
		if (!Manager || (!bServer && !Player.IsValid()))
		{
			Fail(TEXT("Mod pack installation lost its game session."));
			return;
		}
		const FModManagementResult Result = Manager->ImportModPack(Document, Name, Missing);
		if (bAfterDownload || Missing.IsEmpty() || Result.Status != EModManagementStatus::NotFound ||
		    !Distribution::GetSettings().bEnablePlatformDownloads)
		{
			Owner->OnModPackInstalled.Broadcast(Id, Result);
			return;
		}
		AcquireNext();
	}

	void AcquireNext()
	{
		if (!Owner.IsValid())
		{
			return;
		}
		if (!bServer && !Player.IsValid())
		{
			Fail(TEXT("Player session ended during pack installation."));
			return;
		}
		if (!Missing.IsValidIndex(Next))
		{
			Apply(true);
			return;
		}
		const FModPackItem& Item = Missing[Next++];
		FModListing Listing;
		Listing.Guid = Item.Guid;
		Listing.Version = Item.Version;
		// The pack may suggest an existing route, but cannot supply a remote URL or local path.
		if (!Item.Provider.IsNone() && Distribution::Supports(Item.Provider, EModProviderOperation::Download) &&
		    !Item.ItemId.Contains(TEXT("/")) && !Item.ItemId.Contains(TEXT(":")) && !Item.ItemId.Contains(TEXT("\\")))
		{
			Listing.Provider = Item.Provider;
			Listing.ItemId = Item.ItemId;
		}
		Owner->Acquire(Player.Get(), Listing,
		               [Self = AsShared()](bool bSuccess, FModInstallation, FString Error)
		               {
			               if (!bSuccess)
			               {
				               Self->Fail(Error);
				               return;
			               }
			               Self->AcquireNext();
		               });
	}
};
} // namespace Mod::Management

FGuid UModAcquisitionSubsystem::InstallModPack(ULocalPlayer* Player, const FString& Json, const FString& Name)
{
	auto Task = MakeShared<Mod::Management::FPackInstall>();
	Task->Owner = this;
	Task->Player = Player;
	Task->bServer = !Player;
	Task->Document = Json;
	Task->Name = Name;
	AsyncTask(ENamedThreads::GameThread, [Task]() { Task->Apply(false); });
	return Task->Id;
}
