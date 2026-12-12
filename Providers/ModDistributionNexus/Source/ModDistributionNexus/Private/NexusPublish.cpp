// Copyright (c) 2026 Nelaric Contributors
/** @file NexusPublish.cpp
 * @brief Publishes a first main file or an update through the Nexus v3
 * multipart author API.
 */
#include "NexusOperation.h"

#include "Async/Async.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "NexusPackage.h"

namespace Mod::Distribution::Nexus
{
namespace
{
// The v3 API uses opaque global identifiers for files and decimal game-scoped IDs for downloads.
bool IsRouteSegment(const FString& Id)
{
	if (Id.IsEmpty() || Id.Len() > 128)
	{
		return false;
	}
	for (TCHAR Ch : Id)
	{
		if (!FChar::IsAlnum(Ch) && Ch != '-' && Ch != '_')
		{
			return false;
		}
	}
	return true;
}

bool IsFileLabel(const FString& Value, bool bVersion)
{
	if (Value.IsEmpty() || Value.Len() > 50)
	{
		return false;
	}
	for (TCHAR Ch : Value)
	{
		if (Ch <= 127 && (FChar::IsAlnum(Ch) || Ch == '.' || Ch == '-' ||
		                  (!bVersion && (Ch == ' ' || Ch == '_' || Ch == '(' || Ch == ')' || Ch == '\''))))
		{
			continue;
		}
		return false;
	}
	return true;
}

FString IdentityLine(const FGuid& Guid)
{
	return TEXT("UMF-GUID=") + Guid.ToString(EGuidFormats::DigitsWithHyphens);
}
} // namespace

void FOperation::OnPublishTarget(const FJsonObject& Data)
{
	PageId = Field(Data, TEXT("id"));
	if (!IsRouteSegment(PageId) || Field(Data, TEXT("game_scoped_id")) != Item.ItemId)
	{
		Fail(TEXT("InvalidResponse"), TEXT("Nexus returned an unexpected mod page."));
		return;
	}
	FGuid Declared;
	if (!ReadIdentity(Field(Data, TEXT("description")), Declared) ||
	    (Declared.IsValid() && Item.Guid.IsValid() && Declared != Item.Guid))
	{
		Fail(TEXT("IdentityMismatch"), TEXT("The target page declares a conflicting package GUID."), Website());
		return;
	}
	bNeedsMarker = !Declared.IsValid();
	if (!Item.Guid.IsValid())
	{
		Item.Guid = Declared;
	}
	if (!Item.Guid.IsValid() || !IsFileLabel(Item.Version, true) || Item.Changelog.Len() > 65535)
	{
		Fail(TEXT("InvalidRequest"),
		     TEXT("Provide a package GUID, a Nexus file version and a valid changelog length."));
		return;
	}

	const FString Status = Field(Data, TEXT("status"));
	if ((!Request.Visibility.IsEmpty() && !Request.Visibility.Equals(TEXT("public"), ESearchCase::IgnoreCase)) ||
	    (Status != TEXT("published") && !Request.Visibility.IsEmpty()))
	{
		Fail(TEXT("UserActionRequired"), TEXT("Set the requested page visibility on Nexus Mods first."), Website());
		return;
	}

	const TSharedPtr<FJsonObject> Main = Object(Data, TEXT("main_file_version"));
	if (!Main)
	{
		// A pending scan or several optional files can also leave main_file_version null.
		Api(TEXT("/v3/mods/") + PageId + TEXT("/files"), &FOperation::OnPageFiles);
		return;
	}
	bool bPrimary = false;
	int32 Count = 0;
	MainVersionId = Field(*Main, TEXT("game_scoped_id"));
	if (!IsId(MainVersionId) || !Main->TryGetBoolField(TEXT("is_primary"), bPrimary) ||
	    !Main->TryGetNumberField(TEXT("count"), Count) || (!bPrimary && Count != 1))
	{
		Fail(TEXT("UserActionRequired"), TEXT("Select the main file for updates on Nexus Mods."), Website());
		return;
	}
	Api(TEXT("/v3/games/") + Domain + TEXT("/mod-file-versions/") + MainVersionId, &FOperation::OnMainVersion);
}

void FOperation::OnMainVersion(const FJsonObject& Data)
{
	const TSharedPtr<FJsonObject> File = Object(Data, TEXT("file"));
	if (!File || Field(Data, TEXT("game_scoped_id")) != MainVersionId ||
	    Field(Data, TEXT("category")) != TEXT("main") || !IsRouteSegment(Field(*File, TEXT("id"))))
	{
		Fail(TEXT("InvalidResponse"), TEXT("Nexus could not resolve the main file for this update."));
		return;
	}
	GroupId = Field(*File, TEXT("id"));
	if (Item.Name.IsEmpty())
	{
		Item.Name = Field(*File, TEXT("name"));
	}
	CreateUpload();
}

void FOperation::OnPageFiles(const FJsonObject& Data)
{
	const TArray<TSharedPtr<FJsonValue>>* Files = nullptr;
	if (!Data.TryGetArrayField(TEXT("mod_files"), Files) || !Files->IsEmpty())
	{
		Fail(TEXT("UserActionRequired"), TEXT("Choose an available main file on Nexus Mods before updating."),
		     Website());
		return;
	}
	CreateUpload();
}

void FOperation::CreateUpload()
{
	Source = FPackageSource::Open(Request.FilePath);
	if (!Source)
	{
		Fail(TEXT("FileError"), TEXT("The requested UMF package cannot be read."));
		return;
	}
	// Use the same multipart protocol at all sizes. Storage returns its own receipts.
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("filename"), Item.Guid.ToString(EGuidFormats::DigitsWithHyphens) + TEXT(".zip"));
	Body->SetNumberField(TEXT("size_bytes"), Source->Size());
	Api(TEXT("/v3/uploads/multipart"), &FOperation::OnUploadCreated, Body);
}

void FOperation::OnUploadCreated(const FJsonObject& Data)
{
	UploadId = Field(Data, TEXT("id"));
	AssembleUrl = Field(Data, TEXT("complete_presigned_url"));
	FGuid Session;
	if (!FGuid::ParseExact(UploadId, EGuidFormats::DigitsWithHyphens, Session) || !Session.IsValid() ||
	    !IsStorageUrl(AssembleUrl) || !Data.TryGetNumberField(TEXT("part_size_bytes"), PartSize) || PartSize <= 0 ||
	    PartSize > 128 * 1024 * 1024 || !Data.TryGetStringArrayField(TEXT("part_presigned_urls"), Parts) ||
	    Parts.Num() != (Source->Size() + PartSize - 1) / PartSize ||
	    Parts.ContainsByPredicate([](const FString& Url) { return !IsStorageUrl(Url); }))
	{
		Fail(TEXT("InvalidResponse"), TEXT("Invalid Nexus multipart upload instructions."));
		return;
	}
	SendPart();
}

void FOperation::SendPart()
{
	if (PartIndex == Parts.Num())
	{
		const FHttpRequestRef Http = FHttpModule::Get().CreateRequest();
		Http->SetURL(AssembleUrl);
		Http->SetVerb(TEXT("POST"));
		Http->SetHeader(TEXT("Content-Type"), TEXT("application/xml"));
		Http->SetContentAsString(TEXT("<CompleteMultipartUpload>") + Receipts + TEXT("</CompleteMultipartUpload>"));
		Send(Http, &FOperation::OnAssembled);
		return;
	}

	// The reader is sequential. Only one bounded buffer is populated between storage acknowledgements.
	PartRead = Async(EAsyncExecution::ThreadPool,
	                 [Reader = Source, Limit = static_cast<int32>(PartSize)]()
	                 {
		                 TArray<uint8> Bytes;
		                 if (!Reader->ReadPart(Limit, Bytes))
		                 {
			                 Bytes.Reset();
		                 }
		                 return Bytes;
	                 });
	Poll = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(AsShared(), &FOperation::PollPart));
}

bool FOperation::PollPart(float)
{
	if (!PartRead.IsReady())
	{
		return true;
	}
	Poll.Reset();
	TArray<uint8> Bytes = PartRead.Consume();
	const int64 Expected = FMath::Min(PartSize, Source->Size() - PartIndex * PartSize);
	if (Bytes.Num() != Expected)
	{
		Fail(TEXT("FileError"), TEXT("Could not read the complete Nexus upload part."));
		return false;
	}
	const FHttpRequestRef Http = FHttpModule::Get().CreateRequest();
	Http->SetURL(Parts[PartIndex]);
	Http->SetVerb(TEXT("PUT"));
	Http->SetHeader(TEXT("Content-Type"), TEXT("application/octet-stream"));
	Http->SetContent(MoveTemp(Bytes));
	Send(Http, &FOperation::OnPart);
	return false;
}

void FOperation::OnPart(const IHttpResponse& Response)
{
	FString Tag = Response.GetHeader(TEXT("ETag")).TrimStartAndEnd();
	Tag.RemoveFromStart(TEXT("\""));
	Tag.RemoveFromEnd(TEXT("\""));
	if (!IsRouteSegment(Tag))
	{
		Fail(TEXT("InvalidResponse"), TEXT("The upload part did not receive a valid storage ETag."));
		return;
	}
	++PartIndex;
	Receipts += FString::Printf(TEXT("<Part><PartNumber>%d</PartNumber><ETag>%s</ETag></Part>"), PartIndex, *Tag);
	SendPart();
}

void FOperation::OnAssembled(const IHttpResponse& Response)
{
	// Object storage may report an assembly error inside an HTTP 200 response.
	if (Response.GetContentAsString().Contains(TEXT("<Error")))
	{
		Fail(TEXT("TransferFailed"), TEXT("Nexus storage rejected the uploaded parts."));
		return;
	}
	ReadyDeadline = FPlatformTime::Seconds() + 600.0;
	Api(TEXT("/v3/uploads/") + UploadId + TEXT("/finalise"), &FOperation::OnUploadState, {}, TEXT("POST"));
}

void FOperation::OnUploadState(const FJsonObject& Data)
{
	const FString State = Field(Data, TEXT("state"));
	if (Field(Data, TEXT("id")) != UploadId || (State != TEXT("created") && State != TEXT("available")))
	{
		Fail(TEXT("InvalidResponse"), TEXT("Nexus returned an unexpected upload session state."));
		return;
	}
	if (State != TEXT("available"))
	{
		const double Remaining = ReadyDeadline - FPlatformTime::Seconds();
		if (Remaining <= 0)
		{
			Fail(TEXT("Timeout"), TEXT("Nexus has not finished processing the upload."), Website());
			return;
		}
		const float Delay = Remaining > 580.0 ? 2.0f : 15.0f;
		Poll =
		    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(AsShared(), &FOperation::PollUpload), Delay);
		return;
	}

	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("upload_id"), UploadId);
	Body->SetStringField(TEXT("name"), IsFileLabel(Item.Name, false) ? Item.Name : TEXT("UMF Package"));
	Body->SetStringField(TEXT("version"), Item.Version);
	Body->SetStringField(TEXT("file_category"), TEXT("main"));
	Body->SetStringField(TEXT("description"), IdentityLine(Item.Guid));
	Body->SetBoolField(TEXT("update_mod_version"), true);
	if (GroupId.IsEmpty())
	{
		Body->SetStringField(TEXT("mod_id"), PageId);
		Body->SetBoolField(TEXT("primary_mod_manager_download"), true);
		Api(TEXT("/v3/mod-files"), &FOperation::OnPublished, Body);
		return;
	}
	// Omitting the optional flags preserves the author's existing manager and file preferences.
	Api(TEXT("/v3/mod-files/") + GroupId + TEXT("/versions"), &FOperation::OnPublished, Body);
}

bool FOperation::PollUpload(float)
{
	Poll.Reset();
	Api(TEXT("/v3/uploads/") + UploadId, &FOperation::OnUploadState);
	return false;
}

void FOperation::OnPublished(const FJsonObject& Data)
{
	const TSharedPtr<FJsonObject> File = Object(Data, TEXT("file"));
	const TSharedPtr<FJsonObject> Version = Object(Data, TEXT("version"));
	if (GroupId.IsEmpty() ? !IsRouteSegment(Field(Data, TEXT("id")))
	                      : (!File || Field(*File, TEXT("id")) != GroupId || !Version ||
	                         !IsRouteSegment(Field(*Version, TEXT("id")))))
	{
		Fail(TEXT("UserActionRequired"), TEXT("Check the version on Nexus Mods before retrying."), Website());
		return;
	}
	bPublished = true;
	Item.DownloadUrl = Website();
	if (bNeedsMarker)
	{
		// Re-read after the potentially long transfer so we keep edits made while the file was uploading.
		Api(TEXT("/v3/mods/") + PageId, &FOperation::OnCurrentPage);
		return;
	}
	OnPageReady(Data);
}

void FOperation::OnCurrentPage(const FJsonObject& Data)
{
	FString Description = Field(Data, TEXT("description"));
	FGuid Declared;
	if (Field(Data, TEXT("id")) != PageId || !Data.HasField(TEXT("description")) ||
	    !ReadIdentity(Description, Declared) || (Declared.IsValid() && Declared != Item.Guid))
	{
		Fail(TEXT("IdentityMismatch"), TEXT("The mod page changed while uploading."), Website());
		return;
	}
	if (Declared.IsValid())
	{
		OnPageReady(Data);
		return;
	}
	if (!Description.IsEmpty())
	{
		Description += TEXT("\n\n");
	}
	Description += IdentityLine(Item.Guid);
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("description"), Description);
	Api(TEXT("/v3/mods/") + PageId, &FOperation::OnPageReady, Body, TEXT("PATCH"));
}

void FOperation::OnPageReady(const FJsonObject&)
{
	if (Item.Changelog.IsEmpty())
	{
		Succeed();
		return;
	}
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("version"), Item.Version);
	Body->SetStringField(TEXT("changelog"), Item.Changelog);
	Api(TEXT("/v3/mods/") + PageId + TEXT("/changelogs"), &FOperation::OnChangelog, Body);
}

void FOperation::OnChangelog(const FJsonObject& Data)
{
	if (Field(Data, TEXT("version")) != Item.Version)
	{
		Fail(TEXT("InvalidResponse"), TEXT("The changelog was not confirmed for this version."));
		return;
	}
	Succeed();
}
} // namespace Mod::Distribution::Nexus
