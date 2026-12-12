// Copyright (c) 2026 Nelaric Contributors
// Game-scoped catalog, account subscriptions and fresh platform-specific download resolution.
#include "ModioRequest.h"

#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "PlatformHttp.h"

namespace Mod::Distribution::Modio
{
namespace
{
void AddFilter(FString& Path, const TCHAR* Key, const FString& Value)
{
	if (!Value.IsEmpty())
	{
		Path += Path.Contains(TEXT("?")) ? TEXT("&") : TEXT("?");
		Path += Key;
		Path += TEXT("=");
		Path += FPlatformHttp::UrlEncode(Value);
	}
}

void AddPage(FString& Path, const FModProviderRequest& Request)
{
	AddFilter(Path, TEXT("_limit"), LexToString(Request.PageSize));
	AddFilter(Path, TEXT("_offset"), LexToString(static_cast<int64>(Request.Page) * Request.PageSize));
	AddFilter(Path, TEXT("_sort"), Request.Sort);
}

bool MatchesTarget(const FModListing& Requested, const FModListing& Returned)
{
	return (Requested.ItemId.IsEmpty() || Requested.ItemId == Returned.ItemId) &&
	       (!Requested.Guid.IsValid() || Requested.Guid == Returned.Guid);
}
} // namespace

void FOperation::Dispatch()
{
	const EModProviderOperation Op = Request.Operation;
	if ((Op == EModProviderOperation::Search || Op == EModProviderOperation::Subscriptions ||
	     Op == EModProviderOperation::Versions) &&
	    (Request.Page < 0 || Request.PageSize < 1 || Request.PageSize > 100))
	{
		Fail(TEXT("InvalidPage"), TEXT("mod.io requires a nonnegative page and a page size from 1 to 100."));
		return;
	}
	switch (Op)
	{
	case EModProviderOperation::Search:
	case EModProviderOperation::Subscriptions:
		Browse();
		break;
	case EModProviderOperation::CheckConnection:
		CheckConnection();
		break;
	case EModProviderOperation::Publish:
		Publish();
		break;
	default:
		Resolve();
		break;
	}
}

void FOperation::CheckConnection()
{
	SendApi(Api(TEXT("GET"), TEXT("/games/") + GameId),
	        [this](const FJsonObject& Game)
	        {
		        if (LexToString(Number(Game, TEXT("id"))) != GameId)
		        {
			        Fail(TEXT("InvalidResponse"), TEXT("The mod.io game response does not match GameId."));
			        return;
		        }
		        if (AccessToken.IsEmpty())
		        {
			        Succeed();
			        return;
		        }
		        SendApi(Api(TEXT("GET"), TEXT("/me")),
		                [this](const FJsonObject& Account)
		                {
			                // The common contract has no user record. Do not turn account IDs into mod listings.
			                if (Number(Account, TEXT("id")) <= 0)
			                {
				                Fail(TEXT("LoginRequired"), TEXT("No mod.io account was returned."),
				                     Website + TEXT("/me/access"));
				                return;
			                }
			                Succeed();
		                });
	        });
}

void FOperation::Browse()
{
	const bool bSubscriptions = Request.Operation == EModProviderOperation::Subscriptions;
	FString Path = bSubscriptions ? TEXT("/me/subscribed?game_id=") + GameId : ModsPath;
	AddPage(Path, Request);
	AddFilter(Path, TEXT("id"), Request.Listing.ItemId);
	AddFilter(Path, TEXT("_q"), Request.Query);
	AddFilter(Path, TEXT("tags"), FString::Join(Request.Tags, TEXT(",")));
	const TArray<FString> Pairs = MetadataPairs(Request.Listing.Guid, Request.GameVersion, Request.Categories);
	AddFilter(Path, TEXT("metadata_kvp"), FString::Join(Pairs, TEXT(",")));
	SendApi(Api(TEXT("GET"), Path),
	        [this](const FJsonObject& Page)
	        {
		        FModProviderResult Result;
		        TArray<FObject> Rows;
		        if (!ReadPage(Page, Rows, Result.Total))
		        {
			        Fail(TEXT("InvalidResponse"), TEXT("Invalid mod.io catalog page."));
			        return;
		        }
		        for (const FObject& Row : Rows)
		        {
			        FModListing Listing;
			        if (!ReadMod(*Row, GameId, Provider, Platform, Listing) || !MatchesTarget(Request.Listing, Listing))
			        {
				        Fail(TEXT("InvalidResponse"), TEXT("Unexpected mod.io game, item or GUID in the catalog."));
				        return;
			        }
			        Result.Items.Add(MoveTemp(Listing));
		        }
		        Result.bSuccess = true;
		        Finish(MoveTemp(Result));
	        });
}

void FOperation::Resolve()
{
	if (!Request.Listing.ItemId.IsEmpty())
	{
		SendApi(Api(TEXT("GET"), ModsPath / Request.Listing.ItemId),
		        [this](const FJsonObject& Profile) { Select(Profile); });
		return;
	}
	if (!Request.Listing.Guid.IsValid())
	{
		Fail(TEXT("InvalidIdentity"), TEXT("Specify a mod.io item ID or a declared UMF GUID."));
		return;
	}
	FString Path = ModsPath + TEXT("?_limit=2");
	const TArray<FString> Pairs = MetadataPairs(Request.Listing.Guid, FString(), {});
	AddFilter(Path, TEXT("metadata_kvp"), Pairs[0]);
	SendApi(Api(TEXT("GET"), Path),
	        [this](const FJsonObject& Reply)
	        {
		        int32 Total = 0;
		        TArray<FObject> Rows;
		        if (!ReadPage(Reply, Rows, Total) || (Rows.IsEmpty() && Total != 0))
		        {
			        Fail(TEXT("InvalidResponse"), TEXT("Invalid mod.io GUID lookup result."));
			        return;
		        }
		        if (Total == 0)
		        {
			        if (Request.Operation == EModProviderOperation::Publish)
			        {
				        PrepareProfile();
				        return;
			        }
			        Fail(TEXT("NotFound"), TEXT("No mod.io item declares this GUID."));
			        return;
		        }
		        if (Total != 1)
		        {
			        Fail(TEXT("AmbiguousIdentity"),
			             TEXT("Multiple mod.io items declare this GUID. Specify an item ID."));
			        return;
		        }
		        Select(*Rows[0]);
	        });
}

void FOperation::Select(const FJsonObject& Profile)
{
	if (!ReadMod(Profile, GameId, Provider, Platform, Item) || !MatchesTarget(Request.Listing, Item))
	{
		Fail(TEXT("IdentityMismatch"), TEXT("The mod.io profile does not match the requested game and identity."));
		return;
	}
	switch (Request.Operation)
	{
	case EModProviderOperation::Details:
		if (!Request.Listing.Version.IsEmpty() &&
		    !Request.Listing.Version.Equals(Item.Version, ESearchCase::CaseSensitive))
		{
			Versions();
			return;
		}
		Succeed();
		break;
	case EModProviderOperation::Versions:
		Versions();
		break;
	case EModProviderOperation::Download:
		if (Number(Profile, TEXT("status"), -1) != 1 ||
		    (Number(Profile, TEXT("visible"), -1) != 1 && AccessToken.IsEmpty()))
		{
			Fail(TEXT("Unavailable"), TEXT("The mod.io item is not available for download."));
			return;
		}
		if (!Request.Listing.Version.IsEmpty() &&
		    !Request.Listing.Version.Equals(Item.Version, ESearchCase::CaseSensitive))
		{
			Versions();
			return;
		}
		Download();
		break;
	case EModProviderOperation::Subscribe:
	case EModProviderOperation::Unsubscribe:
		ChangeSubscription();
		break;
	case EModProviderOperation::Publish:
		PrepareProfile();
		break;
	case EModProviderOperation::Statistics:
		SendApi(Api(TEXT("GET"), ModsPath / Item.ItemId / TEXT("stats")),
		        [this](const FJsonObject& Stats)
		        {
			        if (LexToString(Number(Stats, TEXT("mod_id"))) != Item.ItemId)
			        {
				        Fail(TEXT("InvalidResponse"), TEXT("Unexpected mod.io statistics record."));
				        return;
			        }
			        ReadStatistics(Stats, Item);
			        Succeed();
		        });
		break;
	default:
		Fail(TEXT("UnsupportedOperation"), TEXT("Unsupported mod.io operation."));
		break;
	}
}

void FOperation::ChangeSubscription()
{
	const bool bSubscribe = Request.Operation == EModProviderOperation::Subscribe;
	const FString Path = ModsPath / Item.ItemId / TEXT("subscribe");
	const FHttpRequestRef Http = Api(bSubscribe ? TEXT("POST") : TEXT("DELETE"), Path);
	if (bSubscribe)
	{
		Http->SetContentAsString(TEXT("include_dependencies=false"));
	}
	SendApi(Http,
	        [this, bSubscribe](const FJsonObject& Response)
	        {
		        if (bSubscribe)
		        {
			        FModListing Updated;
			        if (!ReadMod(Response, GameId, Provider, Platform, Updated) || !MatchesTarget(Item, Updated))
			        {
				        Fail(TEXT("InvalidResponse"), TEXT("Unexpected mod.io subscription record."));
				        return;
			        }
			        Item = MoveTemp(Updated);
		        }
		        Succeed();
	        });
}

void FOperation::Versions()
{
	const bool bExactVersion = Request.Operation != EModProviderOperation::Versions;
	FString Path = ModsPath / Item.ItemId / TEXT("files?platform_status=live_and_approved");
	if (bExactVersion)
	{
		AddFilter(Path, TEXT("version"), Request.Listing.Version);
		AddFilter(Path, TEXT("_sort"), TEXT("-date_added"));
		AddFilter(Path, TEXT("_limit"), TEXT("100"));
	}
	else
	{
		AddPage(Path, Request);
	}

	SendApi(
	    Api(TEXT("GET"), Path),
	    [this, bExactVersion](const FJsonObject& Page)
	    {
		    FModProviderResult Result;
		    TArray<FObject> Rows;
		    if (!ReadPage(Page, Rows, Result.Total))
		    {
			    Fail(TEXT("InvalidResponse"), TEXT("Invalid mod.io release history."));
			    return;
		    }
		    for (const FObject& File : Rows)
		    {
			    FModListing Release = Item;
			    if (!ReadRelease(*File, Platform, Release))
			    {
				    Fail(TEXT("InvalidResponse"), TEXT("The release does not belong to this mod or target platform."));
				    return;
			    }
			    if (!bExactVersion)
			    {
				    Result.Items.Add(MoveTemp(Release));
			    }
			    else if (Release.Version.Equals(Request.Listing.Version, ESearchCase::CaseSensitive))
			    {
				    Item = MoveTemp(Release);
				    if (Request.Operation == EModProviderOperation::Download)
				    {
					    Download();
				    }
				    else
				    {
					    Succeed();
				    }
				    return;
			    }
		    }
		    if (bExactVersion)
		    {
			    Fail(TEXT("VersionNotFound"), TEXT("This mod.io version is unavailable for the requested platform."));
			    return;
		    }
		    Result.bSuccess = true;
		    Finish(MoveTemp(Result));
	    });
}

void FOperation::Download()
{
	if (Item.Size > 0 && Item.DownloadUrl.IsEmpty() && AccessToken.IsEmpty())
	{
		Fail(TEXT("LoginRequired"), TEXT("Sign in to access this mod.io release."), Website + TEXT("/me/access"));
		return;
	}
	if (Item.Size <= 0 || !Item.DownloadUrl.StartsWith(TEXT("https://")))
	{
		Fail(TEXT("FileUnavailable"), TEXT("mod.io did not return a downloadable file for this platform."));
		return;
	}
	// Use only the URL from this operation's fresh file record. It may expire and redirect to a CDN.
	// Deliberately bypass Api() to keep the session, public key and portal headers off the transfer.
	const FHttpRequestRef Http = FHttpModule::Get().CreateRequest();
	Http->SetURL(Item.DownloadUrl);
	Http->SetVerb(TEXT("GET"));
	Sink = MakeShared<FPackageDownload>(Request.FilePath, Item.Size);
	if (!Http->SetResponseBodyReceiveStream(Sink.ToSharedRef()))
	{
		Fail(TEXT("StreamingUnavailable"), TEXT("The HTTP backend cannot stream a mod.io package."));
		return;
	}
	Track(Http, 0, Item.Size);
	Send(Http,
	     [this](const IHttpResponse& Reply)
	     {
		     if (Reply.GetResponseCode() != 200 || !Sink->Commit())
		     {
			     Fail(TEXT("InvalidPackage"),
			          TEXT("Expected a complete single-package ZIP at the staging destination."));
			     return;
		     }
		     Succeed();
	     });
}
} // namespace Mod::Distribution::Modio
