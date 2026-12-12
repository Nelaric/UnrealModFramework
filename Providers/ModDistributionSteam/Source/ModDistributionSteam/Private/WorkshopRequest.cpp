// Copyright (c) 2026 Nelaric Contributors
/** @file WorkshopRequest.cpp
 * @brief Runs Workshop operations on the game thread while the host owns
 * the Steam login, API lifetime and callback pump.
 */
#include "WorkshopRequest.h"

#include "HAL/PlatformTime.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "SteamSharedModule.h"

namespace Mod::Distribution::Steam
{
static constexpr TCHAR LoginAction[] = TEXT("steam://open/main");

static bool HasClient()
{
	// Never enter the delay-loaded Steam DLL before SteamShared has loaded it.
	return FSteamSharedModule::IsAvailable() && FSteamSharedModule::Get().AreSteamDllsLoaded() &&
	       SteamAPI_GetHSteamUser() != 0;
}

FWorkshopRequest::FWorkshopRequest(const FModProviderRequest& InRequest, FProgress InProgress, FComplete InComplete)
    : Request(InRequest), Progress(MoveTemp(InProgress)), Complete(MoveTemp(InComplete))
{
}

bool FWorkshopRequest::BindSession(const FProviderContext* Context)
{
	if (!HasClient() || !SteamUser() || !SteamUser()->BLoggedOn() || !SteamUser()->GetSteamID().IsValid())
	{
		Fail(TEXT("LoginRequired"), TEXT("Sign into the Steam client used by the host game."), LoginAction);
		return false;
	}

	ISteamUGC* Client = SteamUGC();
	ISteamUtils* Utils = SteamUtils();
	if (!Client || !Utils || Utils->GetAppID() == k_uAppIdInvalid)
	{
		Fail(TEXT("SteamUnavailable"), TEXT("The host has no active Steam Workshop interface or application."));
		return false;
	}

	const CSteamID ActiveUser = SteamUser()->GetSteamID();
	const AppId_t ActiveApp = Utils->GetAppID();
	if (Context)
	{
		if (Context->LocalUserIndex != 0 ||
		    (!Context->AccountId.IsEmpty() && Context->AccountId != LexToString(ActiveUser.ConvertToUint64())))
		{
			Fail(TEXT("LoginRequired"), TEXT("The requested user is not the active Steam account."), LoginAction);
			return false;
		}

		FString GameId;
		GConfig->GetString(*Context->Section, TEXT("GameId"), GameId, GGameIni);
		if (!GameId.IsEmpty() && GameId != LexToString(ActiveApp))
		{
			Fail(TEXT("AppIdMismatch"), TEXT("The configured GameId must match the running Steam AppID."));
			return false;
		}
		User = ActiveUser;
		AppId = ActiveApp;
		UGC = Client;
	}
	else if (ActiveUser != User || ActiveApp != AppId || Client != UGC)
	{
		Fail(TEXT("SessionChanged"), TEXT("The active Steam user, application or client changed."));
		return false;
	}
	return true;
}

void FWorkshopRequest::Start(const FProviderContext& Context, FName Instance)
{
	Provider = Instance;
	if (Context.Provider != Provider || (!Request.Listing.Provider.IsNone() && Request.Listing.Provider != Provider))
	{
		Fail(TEXT("ProviderMismatch"), TEXT("The request targets a different provider instance."));
		return;
	}
	if (!BindSession(&Context))
	{
		return;
	}

	const EModProviderOperation Operation = Request.Operation;
	if (Operation == EModProviderOperation::CheckConnection)
	{
		Succeed();
		return;
	}

	bBrowsing = Operation == EModProviderOperation::Search || Operation == EModProviderOperation::Subscriptions;
	if (bBrowsing)
	{
		const int64 Offset = static_cast<int64>(Request.Page) * Request.PageSize;
		if (Request.Page < 0 || Request.PageSize <= 0 || Request.PageSize > 1000 || Offset > MAX_int32)
		{
			Fail(TEXT("InvalidPage"), TEXT("Use zero-based pages of 1 to 1000 Workshop items."));
			return;
		}
		SteamPage = 1 + static_cast<uint32>(Offset / kNumUGCResultsPerPage);
		BeginQuery();
		return;
	}

	const FString& Id = Request.Listing.ItemId;
	if (!Id.IsEmpty() &&
	    (!LexTryParseString(ItemId, *Id) || ItemId == k_PublishedFileIdInvalid || LexToString(ItemId) != Id))
	{
		Fail(TEXT("InvalidItemId"), TEXT("A Steam Workshop item ID must be a positive decimal PublishedFileId."));
		return;
	}
	if (Id.IsEmpty() && !Request.Listing.Guid.IsValid())
	{
		Fail(TEXT("MissingTarget"), TEXT("Supply a Workshop item ID or a mod GUID."));
		return;
	}

	if ((Operation == EModProviderOperation::Download || Operation == EModProviderOperation::Publish) &&
	    (Request.FilePath.IsEmpty() || FPaths::IsRelative(Request.FilePath) ||
	     FPaths::GetCleanFilename(Request.FilePath).IsEmpty()))
	{
		Fail(TEXT("InvalidPath"), TEXT("Workshop transfers require an absolute local archive path."));
		return;
	}
	if (Operation == EModProviderOperation::Publish && !PreparePublication(Request, Publication))
	{
		Fail(TEXT("InvalidPublication"), TEXT("Check the GUID, version, title, visibility and Steam metadata limits."));
		return;
	}
	BeginQuery();
}

void FWorkshopRequest::BeginQuery()
{
	const bool bConfirm = Step == EStep::Copy;
	if (Request.Operation == EModProviderOperation::Subscriptions)
	{
		Query = OpenSubscriptions(*UGC, AppId, User, SteamPage);
	}
	else if (ItemId != k_PublishedFileIdInvalid)
	{
		Query = UGC->CreateQueryUGCDetailsRequest(&ItemId, 1);
	}
	else
	{
		Query = OpenCatalogQuery(*UGC, AppId, Request, SteamPage);
	}

	if (Query == k_UGCQueryHandleInvalid || !UGC->SetReturnMetadata(Query, true) ||
	    !UGC->SetReturnLongDescription(Query, true))
	{
		Fail(TEXT("QueryFailed"), TEXT("Steam could not prepare the requested Workshop query."));
		return;
	}
	Watch(bConfirm ? EStep::Confirm : EStep::Query, UGC->SendQueryUGCRequest(Query), QueryCall);
}

void FWorkshopRequest::ReleaseQuery()
{
	if (Query != k_UGCQueryHandleInvalid)
	{
		if (HasClient() && SteamUGC() == UGC)
		{
			UGC->ReleaseQueryUGCRequest(Query);
		}
		Query = k_UGCQueryHandleInvalid;
	}
}

void FWorkshopRequest::QueryReady(const SteamUGCQueryCompleted_t& Reply)
{
	if (!CheckResult(Reply.m_eResult))
	{
		return;
	}
	if (Reply.m_handle != Query)
	{
		Fail(TEXT("QueryMismatch"), TEXT("Steam returned an unexpected Workshop query handle."));
		return;
	}
	if (bBrowsing)
	{
		ReadPage(Reply);
	}
	else
	{
		ResolveTarget(Reply);
	}
}

void FWorkshopRequest::ReadPage(const SteamUGCQueryCompleted_t& Reply)
{
	Page.Total = static_cast<int32>(FMath::Min<uint32>(Reply.m_unTotalMatchingResults, MAX_int32));
	const int64 Start = static_cast<int64>(Request.Page) * Request.PageSize;
	const int64 End = FMath::Min<int64>(Start + Request.PageSize, Page.Total);
	const int64 Base = static_cast<int64>(SteamPage - 1) * kNumUGCResultsPerPage;
	for (uint32 Index = 0; Index < Reply.m_unNumResultsReturned && Base + Index < End; ++Index)
	{
		if (Base + Index < Start)
		{
			continue;
		}

		SteamUGCDetails_t Details{};
		if (!UGC->GetQueryUGCResult(Query, Index, &Details))
		{
			Fail(TEXT("QueryFailed"), TEXT("Steam failed to read a Workshop search result."));
			return;
		}

		// A public Workshop tag alone is insufficient to establish identity.
		FModListing Listing;
		Listing.Provider = Provider;
		if (Details.m_eResult == k_EResultOK && Details.m_nConsumerAppID == AppId &&
		    ReadListing(*UGC, Query, Index, Details, Listing) &&
		    (!Request.Listing.Guid.IsValid() || Listing.Guid == Request.Listing.Guid))
		{
			Page.Items.Add(MoveTemp(Listing));
		}
	}

	const bool bMore = Reply.m_unNumResultsReturned == kNumUGCResultsPerPage && Base + kNumUGCResultsPerPage < End;
	ReleaseQuery();
	if (bMore)
	{
		++SteamPage;
		BeginQuery();
	}
	else
	{
		Succeed();
	}
}

void FWorkshopRequest::ResolveTarget(const SteamUGCQueryCompleted_t& Reply)
{
	if (Reply.m_unNumResultsReturned == 0)
	{
		if (Request.Operation == EModProviderOperation::Publish && ItemId == k_PublishedFileIdInvalid &&
		    Reply.m_unTotalMatchingResults == 0)
		{
			ReleaseQuery();
			StageUpload();
			return;
		}
		Fail(TEXT("NotFound"), TEXT("The requested Workshop item was not found."));
		return;
	}
	if (Reply.m_unNumResultsReturned != 1 || Reply.m_unTotalMatchingResults > 1)
	{
		Fail(TEXT("AmbiguousTarget"), TEXT("Multiple Workshop items match this GUID. Supply the exact item ID."));
		return;
	}

	SteamUGCDetails_t Details{};
	if (!UGC->GetQueryUGCResult(Query, 0, &Details))
	{
		Fail(TEXT("QueryFailed"), TEXT("Steam failed to read the requested Workshop item."));
		return;
	}
	if (!CheckResult(Details.m_eResult))
	{
		return;
	}
	FModListing Listing;
	Listing.Provider = Provider;
	if (Details.m_nConsumerAppID != AppId ||
	    (ItemId != k_PublishedFileIdInvalid && ItemId != Details.m_nPublishedFileId) ||
	    !ReadListing(*UGC, Query, 0, Details, Listing) ||
	    (Request.Listing.Guid.IsValid() && Listing.Guid != Request.Listing.Guid))
	{
		Fail(TEXT("TargetMismatch"), TEXT("The Workshop application, item or UMF identity does not match."));
		return;
	}
	ReleaseQuery();

	if (Step == EStep::Confirm)
	{
		// DownloadItem can fetch a newer release than the initial lookup.
		if (Listing.Guid != Target.Guid || !Listing.Version.Equals(Target.Version, ESearchCase::CaseSensitive) ||
		    Listing.UpdatedAt != Target.UpdatedAt)
		{
			Fail(TEXT("VersionChanged"), TEXT("The Workshop item changed during the download."));
			return;
		}
		Transfer->KeepDownload();
		Target.Size = Transfer->GetSize();
		Succeed();
		return;
	}

	const bool bVersioned = Request.Operation == EModProviderOperation::Download ||
	                        Request.Operation == EModProviderOperation::Details ||
	                        Request.Operation == EModProviderOperation::Statistics;
	if (bVersioned && !Request.Listing.Version.IsEmpty() &&
	    !Listing.Version.Equals(Request.Listing.Version, ESearchCase::CaseSensitive))
	{
		Fail(TEXT("VersionUnavailable"), TEXT("Steam Workshop can only deliver the current item version."));
		return;
	}

	ItemId = Details.m_nPublishedFileId;
	Target = MoveTemp(Listing);
	DispatchTarget();
}

void FWorkshopRequest::DispatchTarget()
{
	switch (Request.Operation)
	{
	case EModProviderOperation::Details:
	case EModProviderOperation::Statistics:
		Succeed();
		break;
	case EModProviderOperation::Download:
		BeginDownload();
		break;
	case EModProviderOperation::Subscribe:
		Watch(EStep::Subscribe, UGC->SubscribeItem(ItemId), SubscribeCall);
		break;
	case EModProviderOperation::Unsubscribe:
		Watch(EStep::Unsubscribe, UGC->UnsubscribeItem(ItemId), UnsubscribeCall);
		break;
	case EModProviderOperation::Publish:
		StageUpload();
		break;
	default:
		Fail(TEXT("Unsupported"), TEXT("The selected Workshop operation is unavailable."));
		break;
	}
}

void FWorkshopRequest::SubscriptionReady(EResult Result, PublishedFileId_t Id)
{
	if (!CheckResult(Result))
	{
		return;
	}
	if (Id != ItemId)
	{
		Fail(TEXT("TargetMismatch"), TEXT("The Steam subscription reply refers to another item."));
		return;
	}
	Succeed();
}

void FWorkshopRequest::Advance()
{
	switch (Step)
	{
	case EStep::Query:
	case EStep::Confirm:
		if (QueryCall.IsReady())
		{
			QueryReady(QueryCall.Get());
		}
		break;
	case EStep::Subscribe:
		if (SubscribeCall.IsReady())
		{
			SubscriptionReady(SubscribeCall.Get().m_eResult, SubscribeCall.Get().m_nPublishedFileId);
		}
		break;
	case EStep::Unsubscribe:
		if (UnsubscribeCall.IsReady())
		{
			SubscriptionReady(UnsubscribeCall.Get().m_eResult, UnsubscribeCall.Get().m_nPublishedFileId);
		}
		break;
	case EStep::Download:
		if (const TOptional<EResult> Result = Download.GetResult(); Result.IsSet() && CheckResult(Result.GetValue()))
		{
			CopyInstalledItem();
		}
		break;
	case EStep::Copy:
	case EStep::Stage:
		if (!Transfer->IsReady())
		{
			break;
		}
		if (!Transfer->Succeeded())
		{
			Fail(TEXT("FileError"), TEXT("Could not read the archive or exclusively create the destination."));
		}
		else if (Step == EStep::Copy)
		{
			BeginQuery();
		}
		else
		{
			UploadReady();
		}
		break;
	case EStep::Create:
		if (CreateCall.IsReady() && CheckResult(CreateCall.Get().m_eResult))
		{
			ItemId = CreateCall.Get().m_nPublishedFileId;
			if (ItemId == k_PublishedFileIdInvalid)
			{
				Fail(TEXT("CreateFailed"), TEXT("Steam did not allocate a Workshop item ID."));
				break;
			}
			bNeedsAgreement = CreateCall.Get().m_bUserNeedsToAcceptWorkshopLegalAgreement;
			Target.ItemId = LexToString(ItemId);
			SubmitUpdate();
		}
		break;
	case EStep::Submit:
		if (SubmitCall.IsReady())
		{
			SubmissionReady();
		}
		break;
	}
}

bool FWorkshopRequest::Tick()
{
	if (!bFinished)
	{
		if (bCancelled)
		{
			// Defer completion until a local worker has closed its output.
			if (Transfer && !Transfer->IsReady())
			{
				return false;
			}
			Fail(TEXT("Cancelled"), TEXT("The Workshop request was cancelled."));
		}
		else if (FPlatformTime::Seconds() >= Deadline)
		{
			Fail(TEXT("Timeout"), TEXT("The Workshop request timed out while waiting for progress or a callback."));
		}
		else if (BindSession(nullptr))
		{
			ReportProgress();
			if (!bCancelled && !bFinished)
			{
				Advance();
			}
		}
	}

	// Steam can still be reading a submitted directory after local
	// cancellation. Keep it private until acknowledgement or timeout.
	return bFinished && (Step != EStep::Submit || SubmitCall.IsReady() || FPlatformTime::Seconds() >= Deadline);
}

void FWorkshopRequest::Cancel()
{
	if (!bFinished)
	{
		bCancelled = true;
		if (Transfer)
		{
			Transfer->Cancel();
		}
	}
}

void FWorkshopRequest::Shutdown()
{
	if (!bFinished)
	{
		Cancel();
		Fail(TEXT("Cancelled"), TEXT("The Steam Workshop provider is shutting down."));
	}
	Transfer.Reset();
}

bool FWorkshopRequest::CheckResult(EResult Result)
{
	if (Result == k_EResultOK)
	{
		return true;
	}

	switch (Result)
	{
	case k_EResultNotLoggedOn:
	case k_EResultLoggedInElsewhere:
	case k_EResultAccountLogonDenied:
		Fail(TEXT("LoginRequired"), TEXT("Sign into the Steam client and retry."), LoginAction);
		break;
	case k_EResultAccessDenied:
	case k_EResultInsufficientPrivilege:
		Fail(TEXT("AccessDenied"), TEXT("Steam denied access to the selected Workshop item."));
		break;
	case k_EResultFileNotFound:
		Fail(TEXT("NotFound"), TEXT("Steam could not find the Workshop item."));
		break;
	case k_EResultTimeout:
		Fail(TEXT("Timeout"), TEXT("Steam timed out while processing the Workshop request."));
		break;
	case k_EResultNoConnection:
	case k_EResultIOFailure:
		Fail(TEXT("SteamUnavailable"), TEXT("Steam could not deliver the Workshop response."));
		break;
	default:
		Fail(TEXT("SteamError"),
		     FString::Printf(TEXT("Steam Workshop returned EResult %d."), static_cast<int32>(Result)));
		break;
	}
	return false;
}

void FWorkshopRequest::Fail(FName Code, FString Message, FString Action)
{
	FModProviderResult Result;
	Result.bSuccess = false;
	Result.ErrorCode = Code;
	Result.Error = MoveTemp(Message);
	Result.ActionUrl = MoveTemp(Action);

	// Creation and submission are separate operations. Preserve the actual
	// remote ID if submission failed or visibility still needs user action.
	if (Request.Operation == EModProviderOperation::Publish && !Target.ItemId.IsEmpty() &&
	    (Step == EStep::Create || Step == EStep::Submit))
	{
		Result.Items.Add(Target);
		Result.Total = 1;
		if (Result.ActionUrl.IsEmpty())
		{
			Result.ActionUrl = TEXT("https://steamcommunity.com/sharedfiles/filedetails/?id=") + Target.ItemId;
		}
		if (bNeedsAgreement && Code != TEXT("Cancelled"))
		{
			Result.ErrorCode = TEXT("UserActionRequired");
		}
	}
	Finish(MoveTemp(Result));
}

void FWorkshopRequest::Succeed()
{
	FModProviderResult Result = MoveTemp(Page);
	Result.bSuccess = true;
	if (!bBrowsing && Request.Operation != EModProviderOperation::CheckConnection)
	{
		Result.Items.Add(MoveTemp(Target));
		Result.Total = 1;
	}
	if (Request.Operation == EModProviderOperation::Download)
	{
		Result.FilePath = Request.FilePath;
	}
	Finish(MoveTemp(Result));
}

void FWorkshopRequest::Finish(FModProviderResult Result)
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	ReleaseQuery();
	if (Step != EStep::Submit || SubmitCall.IsReady())
	{
		Transfer.Reset();
	}
	Progress = {};
	FComplete Callback = MoveTemp(Complete);
	if (Callback)
	{
		Callback(MoveTemp(Result));
	}
}
} // namespace Mod::Distribution::Steam
