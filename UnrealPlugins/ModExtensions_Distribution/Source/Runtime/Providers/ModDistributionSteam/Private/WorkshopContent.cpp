// Copyright (c) 2026 Nelaric Contributors
/** @file WorkshopContent.cpp
 * @brief Owns Workshop content transfers and the two-stage publish process.
 * @details The host retains authority over client downloads and login.
 */
#if UMF_WITH_STEAM_WORKSHOP
#include "WorkshopRequest.h"

#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"

namespace Mod::Distribution::Steam
{
static constexpr uint32 UnreadyStates = k_EItemStateNeedsUpdate | k_EItemStateDownloading | k_EItemStateDownloadPending;

void FWorkshopRequest::BeginDownload()
{
	const uint32 State = UGC->GetItemState(ItemId);
	if ((State & k_EItemStateLegacyItem) != 0)
	{
		Fail(TEXT("UnsupportedContent"), TEXT("Legacy Steam Cloud items do not use the UMF Workshop folder format."));
		return;
	}
	if ((State & k_EItemStateInstalled) != 0 && (State & UnreadyStates) == 0)
	{
		CopyInstalledItem();
		return;
	}

	// Low priority leaves unrelated downloads running. A direct download
	// also works without changing the user's Workshop subscriptions.
	Download.Listen(AppId, ItemId);
	Step = EStep::Download;
	Deadline = FPlatformTime::Seconds() + TransferTimeout;
	if (!UGC->DownloadItem(ItemId, false))
	{
		Fail(TEXT("DownloadFailed"), TEXT("The Steam client could not start the Workshop download."));
	}
}

void FWorkshopRequest::CopyInstalledItem()
{
	const uint32 State = UGC->GetItemState(ItemId);
	char Folder[4096]{};
	uint64 Size = 0;
	uint32 Timestamp = 0;
	if ((State & k_EItemStateInstalled) == 0 || (State & (UnreadyStates | k_EItemStateLegacyItem)) != 0 ||
	    !UGC->GetItemInstallInfo(ItemId, &Size, Folder, sizeof(Folder), &Timestamp) || !Folder[0])
	{
		Fail(TEXT("InstallUnavailable"), TEXT("Steam did not provide a ready Workshop installation directory."));
		return;
	}

	Step = EStep::Copy;
	Deadline = FPlatformTime::Seconds() + TransferTimeout;
	Transfer = MakeUnique<FWorkshopTransfer>();
	Transfer->CopyDownload(UTF8_TO_TCHAR(Folder), Request.FilePath);
}

void FWorkshopRequest::StageUpload()
{
	Step = EStep::Stage;
	Deadline = FPlatformTime::Seconds() + TransferTimeout;
	Transfer = MakeUnique<FWorkshopTransfer>();
	Transfer->StageUpload(Request.FilePath);
}

void FWorkshopRequest::UploadReady()
{
	Target = Request.Listing;
	Target.Provider = Provider;
	Target.Size = Transfer->GetSize();
	if (ItemId != k_PublishedFileIdInvalid)
	{
		Target.ItemId = LexToString(ItemId);
		SubmitUpdate();
		return;
	}

	// Only a successful, empty GUID lookup can reach CreateItem. A missing
	// explicit ID, lookup failure or invalid local source never creates one.
	if (!Publication.Visibility.IsSet())
	{
		Publication.Visibility = k_ERemoteStoragePublishedFileVisibilityPrivate;
	}
	Watch(EStep::Create, UGC->CreateItem(AppId, k_EWorkshopFileTypeCommunity), CreateCall);
}

void FWorkshopRequest::SubmitUpdate()
{
	Update = UGC->StartItemUpdate(AppId, ItemId);
	if (Update == k_UGCUpdateHandleInvalid ||
	    !ApplyPublication(*UGC, Update, Request, Publication, Transfer->GetUploadFolder()))
	{
		Fail(TEXT("UpdateFailed"), TEXT("Steam rejected the Workshop content or metadata."));
		return;
	}

	Watch(EStep::Submit, UGC->SubmitItemUpdate(Update, TCHAR_TO_UTF8(*Target.Changelog)), SubmitCall);
}

void FWorkshopRequest::SubmissionReady()
{
	const SubmitItemUpdateResult_t& Reply = SubmitCall.Get();
	bNeedsAgreement |= Reply.m_bUserNeedsToAcceptWorkshopLegalAgreement;
	if (!CheckResult(Reply.m_eResult))
	{
		return;
	}
	if (Reply.m_nPublishedFileId != ItemId)
	{
		Fail(TEXT("TargetMismatch"), TEXT("Steam acknowledged an update to a different item."));
		return;
	}
	if (bNeedsAgreement)
	{
		Fail(TEXT("UserActionRequired"), TEXT("Accept the Steam Workshop legal agreement on the item page."));
		return;
	}
	Succeed();
}

void FWorkshopRequest::ReportProgress()
{
	uint64 Bytes = 0;
	uint64 Total = 0;
	switch (Step)
	{
	case EStep::Submit:
		if (UGC->GetItemUpdateProgress(Update, &Bytes, &Total) == k_EItemUpdateStatusInvalid)
		{
			return;
		}
		break;
	case EStep::Download:
		if (!UGC->GetItemDownloadInfo(ItemId, &Bytes, &Total))
		{
			return;
		}
		break;
	case EStep::Stage:
	case EStep::Copy:
		Bytes = Transfer->GetCopied();
		Total = Transfer->GetSize();
		break;
	default:
		return;
	}

	const int64 Done = static_cast<int64>(Bytes);
	const int64 Size = static_cast<int64>(Total);
	if (Done == LastBytes && Size == LastTotal)
	{
		return;
	}
	LastBytes = Done;
	LastTotal = Size;
	Deadline = FPlatformTime::Seconds() + TransferTimeout;

	// Staging and Steam upload are different byte streams. Reserve upload
	// progress for the SDK. Cached downloads still report physical copying.
	if (Progress && Step != EStep::Stage && !(Step == EStep::Copy && Download.GetResult().IsSet()))
	{
		Progress(Done, Size);
	}
}
} // namespace Mod::Distribution::Steam
#endif
