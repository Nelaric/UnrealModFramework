// Copyright (c) 2026 Nelaric Contributors
/** @file ModPublishing.cpp
 * @brief Validates explicit release plans and journals each remote
 * operation for updates and retries.
 */
#include "ModPublishing.h"

#include "Misc/DateTime.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "PublishArchive.h"
#include "PublishingFiles.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, ModPublishing)

namespace Mod::Publishing
{
namespace
{
/// Guard against overlapping releases sharing a journal in the same Editor.
TSet<FString> ActiveHistories;

FString HistoryPath(const FString& ProjectFile, const FGuid& Guid)
{
	return FPaths::GetPath(ProjectFile) / TEXT("Saved/ModPublishing") /
	       (Guid.ToString(EGuidFormats::Digits) + TEXT(".json"));
}

FModPublishReport ReadHistory(const FString& Path, const FGuid& Guid)
{
	FModPublishReport History;
	if (!FPaths::FileExists(Path))
	{
		History.bSuccess = true;
		return History;
	}
	FString Error;
	if (!Files::Read(Path, History, Error) || !History.bSuccess ||
	    History.Receipts.ContainsByPredicate(
	        [&Guid](const FModPublishReceipt& Receipt)
	        {
		        return Receipt.Guid != Guid || Receipt.Provider.IsNone() || Receipt.FilePath.IsEmpty() ||
		               Receipt.Version.IsEmpty() || (Receipt.bSuccess && Receipt.ItemId.IsEmpty());
	        }))
	{
		History = FModPublishReport();
		History.Error = Error.IsEmpty() ? TEXT("Invalid Mod publication history: ") + Path : Error;
	}
	return History;
}

bool BuildDescription(const FModPublishDraft& Draft, FString& Description, FString& Error)
{
	Description = Draft.Description;
	// All adapters support a single preview. Include the rest and their captions as portable public links.
	for (const FModPublishScreenshot& Image : Draft.Screenshots)
	{
		if ((!Image.Url.StartsWith(TEXT("https://")) && !Image.Url.StartsWith(TEXT("http://"))) ||
		    Image.Url.Contains(TEXT("\n")) || Image.Url.Contains(TEXT("\r")))
		{
			Error = TEXT("Screenshots require public HTTP or HTTPS URLs.");
			return false;
		}
		if (!Description.IsEmpty())
		{
			Description += TEXT("\n\n");
		}
		if (!Image.Caption.IsEmpty())
		{
			Description += Image.Caption + TEXT("\n");
		}
		Description += Image.Url;
	}
	return true;
}

bool PrepareFiles(const FModPublishDraft& Draft, const FString& ProjectFile,
                  TArray<FModProviderRequest>& FilesToPublish, FString& Error)
{
	FString Description;
	if (!BuildDescription(Draft, Description, Error))
	{
		return false;
	}
	TSet<FString> Paths;
	for (const FString& File : Draft.Files)
	{
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::GetPath(ProjectFile), File);
		FModProviderRequest& Request = FilesToPublish.AddDefaulted_GetRef();
		if (!ReadArchive(Path, Request, Error))
		{
			return false;
		}
		FModListing& Listing = Request.Listing;
		const FModProviderRequest& First = FilesToPublish[0];
		if (Paths.Contains(Path) || First.Listing.Guid != Listing.Guid || First.Listing.Version != Listing.Version ||
		    First.GameVersion != Request.GameVersion)
		{
			Error = TEXT("Select distinct archives for one Mod GUID, version and game release.");
			return false;
		}
		Paths.Add(Path);
		if (!Draft.Title.IsEmpty())
		{
			Listing.Name = Draft.Title;
		}
		Listing.Author = Draft.Author;
		Listing.Description = Description;
		Listing.Changelog = Draft.Changelog;
		Listing.License = Draft.License;
		Listing.Tags = Draft.Tags;
		Listing.Categories = Draft.Categories;
		if (!Draft.Screenshots.IsEmpty())
		{
			Listing.PreviewUrl = Draft.Screenshots[0].Url;
		}
	}
	return true;
}

bool ShouldRetry(const FModPublishReport& History, FName Provider, const FModProviderRequest& File)
{
	for (int32 Index = History.Receipts.Num() - 1; Index >= 0; --Index)
	{
		const FModPublishReceipt& Receipt = History.Receipts[Index];
		if (Receipt.Provider == Provider && Receipt.Version == File.Listing.Version &&
		    FPaths::IsSamePath(Receipt.FilePath, File.FilePath))
		{
			return !Receipt.bSuccess;
		}
	}
	return false;
}

/** @brief A provider can create an item and then fail to attach its file.
 * Preserve that ID even on failure.
 */
FString AssociatedItem(const FModPublishReport& History, FName Provider)
{
	for (int32 Index = History.Receipts.Num() - 1; Index >= 0; --Index)
	{
		const FModPublishReceipt& Receipt = History.Receipts[Index];
		if (Receipt.Provider == Provider && !Receipt.ItemId.IsEmpty())
		{
			return Receipt.ItemId;
		}
	}
	return {};
}

FModProviderResult Failure(FName Code, const FString& Error)
{
	FModProviderResult Result;
	Result.ErrorCode = Code;
	Result.Error = Error;
	return Result;
}

/** @brief The dispatcher retains the batch through the current completion.
 * Inline completions drain iteratively.
 */
class FPublishBatch final : public TSharedFromThis<FPublishBatch>
{
public:
	explicit FPublishBatch(TFunction<void(FModPublishReport)> InComplete) : Complete(MoveTemp(InComplete))
	{
	}

	void Start(const FModPublishDraft& Draft, EModPublishMode Mode)
	{
		FString ProjectFile;
		TArray<FModProviderRequest> Archives;
		if (Draft.Files.IsEmpty() || Draft.Destinations.IsEmpty())
		{
			Finish(TEXT("Select at least one .mod file and one provider."));
			return;
		}
		FString Error;
		if (!Files::ResolveProject(Draft.ProjectFile, ProjectFile, Error) ||
		    !PrepareFiles(Draft, ProjectFile, Archives, Error))
		{
			Finish(Error);
			return;
		}
		Path = HistoryPath(ProjectFile, Archives[0].Listing.Guid);
		if (ActiveHistories.Contains(Path))
		{
			Finish(TEXT("A release for this project and Mod GUID is already in progress."));
			return;
		}
		History = ReadHistory(Path, Archives[0].Listing.Guid);
		if (!History.bSuccess)
		{
			Finish(History.Error);
			return;
		}
		if (!SelectRequests(Draft.Destinations, Archives, Mode, Error))
		{
			Finish(Error);
			return;
		}
		ActiveHistories.Add(Path);
		bOwnsHistory = true;
		Pump();
	}

	void Cancel()
	{
		if (!Complete || bCancelled)
		{
			return;
		}
		bCancelled = true;
		if (CancelTransfer)
		{
			auto Stop = MoveTemp(CancelTransfer);
			Stop();
		}
		if (bWaiting)
		{
			OnResult(Failure(TEXT("Cancelled"), TEXT("Publication cancelled. Check the remote item before retrying.")));
		}
	}

private:
	bool SelectRequests(const TArray<FModPublishDestination>& Destinations, const TArray<FModProviderRequest>& Archives,
	                    EModPublishMode Mode, FString& Error)
	{
		for (const FModPublishDestination& Destination : Destinations)
		{
			const FName Provider = Destination.Provider;
			if (Provider.IsNone() || Items.Contains(Provider))
			{
				Error = TEXT("Each destination requires a distinct provider instance name.");
				return false;
			}
			FString ItemId = Destination.ItemId.IsEmpty() ? AssociatedItem(History, Provider) : Destination.ItemId;
			if (ItemId.IsEmpty() &&
			    History.Receipts.ContainsByPredicate(
			        [Provider](const FModPublishReceipt& Receipt)
			        { return Receipt.Provider == Provider && Receipt.ErrorCode == TEXT("MissingItemId"); }))
			{
				Error = TEXT("Supply the existing remote item ID before publishing again to ") + Provider.ToString();
				return false;
			}
			Items.Add(Provider, MoveTemp(ItemId));
			for (const FModProviderRequest& Archive : Archives)
			{
				if (Mode == EModPublishMode::RetryFailed && !ShouldRetry(History, Provider, Archive))
				{
					continue;
				}
				FModProviderRequest& Request = Requests.Add_GetRef(Archive);
				Request.Listing.Provider = Provider;
				Request.Visibility = Destination.Visibility;
			}
		}
		if (Requests.IsEmpty())
		{
			Error = TEXT("No failed attempts match these files, version and providers.");
			return false;
		}
		return true;
	}

	void Pump()
	{
		if (bPumping)
		{
			return;
		}
		TGuardValue<bool> Guard(bPumping, true);
		while (Complete && !bWaiting)
		{
			if (bCancelled || Next == Requests.Num())
			{
				Finish(bCancelled ? TEXT("Publication cancelled.") : Report.Error);
				return;
			}
			FModProviderRequest& Request = Requests[Next];
			const FName Provider = Request.Listing.Provider;
			Request.Listing.ItemId = Items.FindChecked(Provider);
			bWaiting = true;
			if (FailedCreations.Contains(Provider))
			{
				OnResult(Failure(TEXT("CreateFailed"), TEXT("The first target did not obtain a remote item ID.")));
				continue;
			}
			auto Cancel =
			    Distribution::Execute(nullptr, Provider, Request, {}, [Self = AsShared()](FModProviderResult Result)
			                          { Self->OnResult(MoveTemp(Result)); });
			// A synchronous provider may have completed or ended the batch before Execute returns.
			if (bWaiting)
			{
				CancelTransfer = MoveTemp(Cancel);
			}
		}
	}

	void OnResult(FModProviderResult Result)
	{
		if (!bWaiting)
		{
			return;
		}
		bWaiting = false;
		CancelTransfer = nullptr;
		const FModProviderRequest& Request = Requests[Next++];
		const FName Provider = Request.Listing.Provider;
		FString& ItemId = Items.FindChecked(Provider);
		for (const FModListing& Item : Result.Items)
		{
			if (Item.Provider != Provider || (Item.Guid.IsValid() && Item.Guid != Request.Listing.Guid) ||
			    (!ItemId.IsEmpty() && !Item.ItemId.IsEmpty() && ItemId != Item.ItemId))
			{
				Result = Failure(TEXT("ItemMismatch"), TEXT("The provider returned a conflicting item identity."));
				break;
			}
			if (!Item.ItemId.IsEmpty())
			{
				ItemId = Item.ItemId;
			}
		}
		if (ItemId.IsEmpty())
		{
			// Do not open a second work for another target after a failed or ambiguous create.
			FailedCreations.Add(Provider);
			if (Result.bSuccess)
			{
				Result = Failure(TEXT("MissingItemId"), TEXT("The provider accepted the upload without an item ID."));
			}
		}
		FModPublishReceipt& Receipt = Report.Receipts.AddDefaulted_GetRef();
		Receipt.Guid = Request.Listing.Guid;
		Receipt.Provider = Provider;
		Receipt.Version = Request.Listing.Version;
		Receipt.FilePath = Request.FilePath;
		Receipt.Platforms = Request.Listing.Platforms;
		Receipt.ItemId = ItemId;
		Receipt.CompletedAt = FDateTime::UtcNow().ToIso8601();
		Receipt.bSuccess = Result.bSuccess;
		Receipt.ErrorCode = Result.ErrorCode;
		Receipt.Error = MoveTemp(Result.Error);
		Receipt.ActionUrl = MoveTemp(Result.ActionUrl);
		if (!Receipt.bSuccess)
		{
			Report.Error = TEXT("One or more targets failed. See the publication receipts.");
		}
		History.Receipts.Add(Receipt);
		FString Error;
		if (!Files::Write(Path, History, Error))
		{
			Finish(Error + TEXT(" Keep the returned item IDs for the next publish."));
			return;
		}
		Pump();
	}

	void Finish(const FString& Error)
	{
		if (bOwnsHistory)
		{
			ActiveHistories.Remove(Path);
		}
		Report.bSuccess = Error.IsEmpty();
		Report.Error = Error;
		auto Deliver = MoveTemp(Complete);
		Deliver(MoveTemp(Report));
	}

	TFunction<void(FModPublishReport)> Complete;
	TFunction<void()> CancelTransfer;
	TArray<FModProviderRequest> Requests;
	TMap<FName, FString> Items;
	TSet<FName> FailedCreations;
	FModPublishReport History;
	FModPublishReport Report;
	FString Path;
	int32 Next = 0;
	bool bOwnsHistory = false;
	bool bWaiting = false;
	bool bPumping = false;
	bool bCancelled = false;
};
} // namespace

TFunction<void()> Publish(const FModPublishDraft& Draft, EModPublishMode Mode,
                          TFunction<void(FModPublishReport)> Complete)
{
	const TSharedRef<FPublishBatch> Batch = MakeShared<FPublishBatch>(MoveTemp(Complete));
	Batch->Start(Draft, Mode);
	const TWeakPtr<FPublishBatch> Weak = Batch;
	return [Weak]
	{
		if (const auto Active = Weak.Pin())
		{
			Active->Cancel();
		}
	};
}
} // namespace Mod::Publishing

bool UModPublishingLibrary::SavePublishDraft(const FString& FilePath, const FModPublishDraft& Draft, FString& Error)
{
	Error.Reset();
	using namespace Mod::Publishing;
	return Files::Write(Files::EditorPath(FilePath), Draft, Error);
}

bool UModPublishingLibrary::LoadPublishDraft(const FString& FilePath, FModPublishDraft& Draft, FString& Error)
{
	Error.Reset();
	Draft = FModPublishDraft();
	using namespace Mod::Publishing;
	return Files::Read(Files::EditorPath(FilePath), Draft, Error);
}

FModPublishReport UModPublishingLibrary::GetPublishHistory(const FString& ProjectFile, FGuid Guid)
{
	using namespace Mod::Publishing;
	FModPublishReport Report;
	if (!Guid.IsValid())
	{
		Report.Error = TEXT("A valid Mod GUID is required.");
		return Report;
	}
	FString Resolved;
	if (!Files::ResolveProject(ProjectFile, Resolved, Report.Error))
	{
		return Report;
	}
	return ReadHistory(HistoryPath(Resolved, Guid), Guid);
}

void UModPublishingLibrary::PublishMod(const FModPublishDraft& Draft, EModPublishMode Mode,
                                       FOnModPublishComplete Complete)
{
	if (Complete.IsBound())
	{
		Mod::Publishing::Publish(Draft, Mode,
		                         [Complete](FModPublishReport Report) { Complete.ExecuteIfBound(Report); });
	}
}
