// Copyright (c) 2026 Nelaric Contributors
/** @file NexusDownload.cpp
 * @brief Resolves a mod's physical versions, redeems website grants and
 * streams signed CDN responses.
 */
#include "NexusOperation.h"

#include "GenericPlatform/GenericPlatformHttp.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "NexusPackage.h"

namespace Mod::Distribution::Nexus
{
namespace
{
/** @brief Nexus file IDs are scoped to the game. The persistent listing ID
 * always identifies the mod page.
 */
struct FVersion
{
	FString Id;
	FString Version;
	FString Changes;
	FGuid Guid;
	int64 Size = 0;
	int64 Downloads = 0;
	int64 Uploaded = 0;
	bool bMain = false;
	bool bPrimary = false;
	bool bManager = false;
	bool bRequirements = false;

	bool Parse(const FJsonObject& File, const FModListing& Mod)
	{
		const FString Category = Field(File, TEXT("category")).ToUpper();
		Id = Field(File, TEXT("fileId"));
		Version = Field(File, TEXT("version"));
		if (Field(File, TEXT("modId")) != Mod.ItemId || !IsId(Id) || Version.IsEmpty() || Category == TEXT("REMOVED") ||
		    Category == TEXT("ARCHIVED") || Category.IsEmpty() ||
		    !ReadIdentity(Field(File, TEXT("description")), Guid) ||
		    (Guid.IsValid() && Mod.Guid.IsValid() && Guid != Mod.Guid))
		{
			return false;
		}
		bMain = Category == TEXT("MAIN");
		bPrimary = Field(File, TEXT("primary")) == TEXT("1");
		bManager = Field(File, TEXT("manager")) == TEXT("1");
		bRequirements = Field(File, TEXT("requirementsAlert")) == TEXT("1");
		File.TryGetNumberField(TEXT("sizeInBytes"), Size);
		File.TryGetNumberField(TEXT("totalDownloads"), Downloads);
		File.TryGetNumberField(TEXT("date"), Uploaded);
		TArray<FString> Lines;
		if (File.TryGetStringArrayField(TEXT("changelogText"), Lines))
		{
			Changes = FString::Join(Lines, TEXT("\n"));
		}
		return Size >= 0;
	}

	FModListing Listing(const FModListing& Mod, const FString& Page) const
	{
		FModListing Result = Mod;
		if (Guid.IsValid())
		{
			Result.Guid = Guid;
		}
		Result.Version = Version;
		Result.Size = Size;
		Result.Downloads = Downloads;
		Result.Changelog = Changes;
		Result.DownloadUrl = Page;
		if (Uploaded > 0 && Uploaded <= 253402300799LL)
		{
			Result.UpdatedAt = FDateTime::FromUnixTimestamp(Uploaded).ToIso8601();
		}
		return Result;
	}
};
} // namespace

void FOperation::SelectFiles(const TArray<TSharedPtr<FJsonValue>>& Files)
{
	TArray<FVersion> Versions;
	for (const TSharedPtr<FJsonValue>& Value : Files)
	{
		const TSharedPtr<FJsonObject>* File = nullptr;
		FVersion Version;
		if (Value->TryGetObject(File) && Version.Parse(**File, Item))
		{
			Versions.Add(MoveTemp(Version));
		}
	}
	if (Request.Operation == EModProviderOperation::Versions)
	{
		Versions.Sort([](const FVersion& A, const FVersion& B) { return A.Uploaded > B.Uploaded; });
		FModProviderResult Result{};
		Result.bSuccess = true;
		for (const FVersion& Version : Versions)
		{
			Result.Items.Add(Version.Listing(Item, Website(Version.Id)));
		}
		Result.Total = Result.Items.Num();
		Finish(MoveTemp(Result));
		return;
	}

	// Accept only our public file selector or the exact NXM route addressed to this game and mod.
	// Neither is fetched directly. The signed storage URL always comes from the API.
	const FString& Url = Request.Listing.DownloadUrl;
	const bool bGrant = Url.StartsWith(TEXT("nxm://"));
	FString SelectedId;
	if (bGrant)
	{
		const FString Prefix = TEXT("nxm://") + Domain + TEXT("/mods/") + Item.ItemId + TEXT("/files/");
		int32 QueryStart = INDEX_NONE;
		FString Route = Url.FindChar('?', QueryStart) ? Url.Left(QueryStart) : Url;
		if (!Route.RemoveFromStart(Prefix) || !IsId(Route))
		{
			Fail(TEXT("UserActionRequired"), TEXT("Request a new Nexus link for this game and mod."), Website());
			return;
		}
		SelectedId = Route;
	}
	else if (Url.StartsWith(Website() + TEXT("&file_id=")))
	{
		SelectedId = FGenericPlatformHttp::GetUrlParameter(Url, TEXT("file_id")).Get(FString());
	}

	const FString& Wanted = Request.Listing.Version;
	const FVersion* Choice = nullptr;
	bool bAmbiguous = false;
	for (const FVersion& File : Versions)
	{
		if ((!SelectedId.IsEmpty() && File.Id != SelectedId) ||
		    (!Wanted.IsEmpty() && !File.Version.Equals(Wanted, ESearchCase::CaseSensitive)) ||
		    (Wanted.IsEmpty() && SelectedId.IsEmpty() && !File.bMain))
		{
			continue;
		}
		if (!Choice || (File.bPrimary && !Choice->bPrimary))
		{
			Choice = &File;
			bAmbiguous = false;
		}
		else if (Choice->bPrimary == File.bPrimary)
		{
			bAmbiguous = true;
		}
	}
	if (!Choice || bAmbiguous)
	{
		Fail(TEXT("UserActionRequired"), TEXT("Select an available, unambiguous file version on Nexus Mods."),
		     Website());
		return;
	}
	Item = Choice->Listing(Item, Website(Choice->Id));
	if (!Choice->bManager || (Choice->bRequirements && !bGrant))
	{
		Fail(TEXT("UserActionRequired"), TEXT("Review the file requirements or download manually on Nexus Mods."),
		     Item.DownloadUrl);
		return;
	}
	RequestLinks(Choice->Id);
}

void FOperation::RequestLinks(const FString& FileId)
{
	FString Path = TEXT("/v3/games/") + Domain + TEXT("/mod-file-versions/") + FileId + TEXT("/download-link");
	const FString& Url = Request.Listing.DownloadUrl;
	if (Url.StartsWith(TEXT("nxm://")))
	{
		const TOptional<FString> Key = FGenericPlatformHttp::GetUrlParameter(Url, TEXT("key"));
		const TOptional<FString> Expires = FGenericPlatformHttp::GetUrlParameter(Url, TEXT("expires"));
		const TOptional<FString> User = FGenericPlatformHttp::GetUrlParameter(Url, TEXT("user_id"));
		int64 Until = 0;
		if ((User && !Context.AccountId.IsEmpty() && *User != Context.AccountId) ||
		    ((Key || Expires) &&
		     (!Key || Key->IsEmpty() || !Expires || !IsId(*Expires) || !LexTryParseString(Until, **Expires) ||
		      Until <= FDateTime::UtcNow().ToUnixTimestamp())))
		{
			Fail(TEXT("UserActionRequired"), TEXT("Get a fresh download link for the signed-in Nexus account."),
			     Item.DownloadUrl);
			return;
		}
		if (Key)
		{
			Path += TEXT("?key=") + FGenericPlatformHttp::UrlEncode(*Key) + TEXT("&expires=") + *Expires;
		}
	}
	// Nexus evaluates direct-download eligibility and premium status. Never synthesize a free-user grant.
	Api(Path, &FOperation::OnLinks);
}

void FOperation::OnLinks(const FJsonObject& Data)
{
	const TArray<TSharedPtr<FJsonValue>>* Links = nullptr;
	FString Url;
	if (Data.TryGetArrayField(TEXT("links"), Links))
	{
		for (const TSharedPtr<FJsonValue>& Link : *Links)
		{
			const TSharedPtr<FJsonObject>* Mirror = nullptr;
			if (Link->TryGetObject(Mirror) && IsStorageUrl(Field(**Mirror, TEXT("url"))))
			{
				Url = Field(**Mirror, TEXT("url"));
				break;
			}
		}
	}
	if (Url.IsEmpty())
	{
		Fail(TEXT("UserActionRequired"), TEXT("Nexus did not provide an eligible HTTPS download."), Item.DownloadUrl);
		return;
	}
	Sink = FPackageSink::Open(Request.FilePath, Item.Size);
	if (!Sink)
	{
		Fail(TEXT("FileError"), TEXT("Could not create a new package at the requested temporary path."));
		return;
	}
	const FHttpRequestRef Http = FHttpModule::Get().CreateRequest();
	Http->SetURL(Url);
	Http->SetVerb(TEXT("GET"));
	Http->SetHeader(TEXT("Accept-Encoding"), TEXT("identity"));
	if (!Http->SetResponseBodyReceiveStream(Sink.ToSharedRef()))
	{
		Fail(TEXT("TransferFailed"), TEXT("The HTTP backend cannot stream the Nexus package."));
		return;
	}
	Send(Http, &FOperation::OnDownloaded);
}

void FOperation::OnDownloaded(const IHttpResponse& Response)
{
	if (Response.GetResponseCode() != 200 || Response.GetContentLength() > uint64(MAX_int64))
	{
		Fail(TEXT("TransferFailed"), TEXT("Nexus did not return a complete file."));
		return;
	}
	Item.Size = Sink->Commit(static_cast<int64>(Response.GetContentLength()));
	if (Item.Size == 0)
	{
		Fail(TEXT("InvalidPackage"), TEXT("Expected a complete UMF package or a ZIP containing a single .mod file."));
		return;
	}
	Succeed();
}
} // namespace Mod::Distribution::Nexus
