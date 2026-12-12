// Copyright (c) 2026 Nelaric Contributors
/** @file NexusCatalog.cpp
 * @brief Maps game-scoped Nexus records to UMF listings. Only declared
 * GUIDs are package identities.
 */
#include "NexusOperation.h"

#include "Dom/JsonValue.h"

namespace Mod::Distribution::Nexus
{
namespace
{
// https://graphql.nexusmods.com/ documents the shared Mod selection and ModsFilter operators.
constexpr TCHAR ModFields[] = TEXT("modId game { domainName } name description author version pictureUrl ")
    TEXT("category tags { name } createdAt updatedAt downloads fileSize");

TSharedRef<FJsonObject> Query(const FString& Document, const TSharedRef<FJsonObject>& Variables)
{
	TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("query"), Document);
	Body->SetObjectField(TEXT("variables"), Variables);
	return Body;
}

void FilterValues(FJsonObject& Filter, const TCHAR* Key, const TArray<FString>& Values,
                  const TCHAR* Operator = TEXT("EQUALS"))
{
	TArray<TSharedPtr<FJsonValue>> Clauses;
	for (const FString& Value : Values)
	{
		if (Value.IsEmpty())
		{
			continue;
		}
		const TSharedRef<FJsonObject> Clause = MakeShared<FJsonObject>();
		Clause->SetStringField(TEXT("value"), Value);
		Clause->SetStringField(TEXT("op"), Operator);
		Clauses.Add(MakeShared<FJsonValueObject>(Clause));
	}
	if (!Clauses.IsEmpty())
	{
		Filter.SetArrayField(Key, Clauses);
	}
}

FString SortField(const FModProviderRequest& Request)
{
	const FString Sort = Request.Sort.ToLower();
	if (Sort == TEXT("downloads") || Sort == TEXT("popular"))
	{
		return TEXT("downloads");
	}
	if (Sort == TEXT("newest") || Sort == TEXT("createdat") || Sort == TEXT("publishedat"))
	{
		return TEXT("createdAt");
	}
	if (Sort == TEXT("name") || Sort == TEXT("endorsements") || Sort == TEXT("size"))
	{
		return Sort;
	}
	if (Sort == TEXT("updated") || Sort == TEXT("updatedat") || Request.Query.IsEmpty())
	{
		return TEXT("updatedAt");
	}
	return TEXT("relevance");
}

bool ParseMod(const FJsonObject& Node, const FString& Domain, FName Provider, FModListing& Listing)
{
	const TSharedPtr<FJsonObject> Game = Object(Node, TEXT("game"));
	int32 Id = 0;
	if (!Game || !Field(*Game, TEXT("domainName")).Equals(Domain, ESearchCase::IgnoreCase) ||
	    !Node.TryGetNumberField(TEXT("modId"), Id) || Id <= 0 || !Node.TryGetStringField(TEXT("name"), Listing.Name))
	{
		return false;
	}

	Listing.Provider = Provider;
	Listing.ItemId = FString::FromInt(Id);
	Listing.Version = Field(Node, TEXT("version"));
	Listing.Description = Field(Node, TEXT("description"));
	Listing.Author = Field(Node, TEXT("author"));
	Listing.PreviewUrl = Field(Node, TEXT("pictureUrl"));
	Listing.PublishedAt = Field(Node, TEXT("createdAt"));
	Listing.UpdatedAt = Field(Node, TEXT("updatedAt"));
	Node.TryGetNumberField(TEXT("downloads"), Listing.Downloads);
	int32 Kilobytes = 0;
	if (Node.TryGetNumberField(TEXT("fileSize"), Kilobytes) && Kilobytes > 0)
	{
		Listing.Size = int64(Kilobytes) * 1024;
	}
	const FString Category = Field(Node, TEXT("category"));
	if (!Category.IsEmpty())
	{
		Listing.Categories.Add(Category);
	}
	const TArray<TSharedPtr<FJsonValue>>* Tags = nullptr;
	if (Node.TryGetArrayField(TEXT("tags"), Tags))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Tags)
		{
			const TSharedPtr<FJsonObject>* Tag = nullptr;
			if (Value->TryGetObject(Tag))
			{
				Listing.Tags.Add(Field(**Tag, TEXT("name")));
			}
		}
	}
	return ReadIdentity(Listing.Description, Listing.Guid);
}
} // namespace

bool ReadIdentity(const FString& Description, FGuid& Out)
{
	Out.Invalidate();
	const FString Marker = TEXT("UMF-GUID=");
	int32 Start = 0;
	while (Start < Description.Len())
	{
		const int32 Found = Description.Find(Marker, ESearchCase::IgnoreCase, ESearchDir::FromStart, Start);
		if (Found == INDEX_NONE)
		{
			break;
		}
		Start = Found + Marker.Len();
		FGuid Parsed;
		if (!FGuid::ParseExact(Description.Mid(Start, 36), EGuidFormats::DigitsWithHyphens, Parsed) ||
		    !Parsed.IsValid() || (Out.IsValid() && Out != Parsed))
		{
			return false;
		}
		Out = Parsed;
		Start += 36;
	}
	return true;
}

void FOperation::OnAccount(const FJsonObject&)
{
	ResolveGame();
}

void FOperation::ResolveGame()
{
	const TSharedRef<FJsonObject> Variables = MakeShared<FJsonObject>();
	Variables->SetStringField(TEXT("domain"), Domain);
	Api(TEXT("/v2/graphql"), &FOperation::OnGame,
	    Query(TEXT("query Game($domain:String!){game(domainName:$domain){id domainName}}"), Variables));
}

void FOperation::OnGame(const FJsonObject& Data)
{
	const TSharedPtr<FJsonObject> Game = Object(Data, TEXT("game"));
	if (!Game || !Field(*Game, TEXT("domainName")).Equals(Domain, ESearchCase::IgnoreCase) ||
	    !IsId(Field(*Game, TEXT("id"))))
	{
		Fail(TEXT("InvalidConfiguration"), TEXT("Nexus could not resolve the configured GameDomain."));
		return;
	}
	Runtime.GameIds.Add(Domain, Field(*Game, TEXT("id")));
	if (Request.Operation == EModProviderOperation::CheckConnection)
	{
		Succeed();
		return;
	}
	ResolveItem();
}

void FOperation::Search()
{
	const bool bLookup = Request.Operation != EModProviderOperation::Search;
	const int32 Count = bLookup || Request.PageSize == 0 ? 20 : Request.PageSize;
	if (Count < 1 || Count > 100 || (!bLookup && (Request.Page < 0 || Request.Page > MAX_int32 / Count)))
	{
		Fail(TEXT("InvalidRequest"), TEXT("Use a zero-based Nexus page and a page size between 1 and 100."));
		return;
	}
	const TSharedRef<FJsonObject> Filter = MakeShared<FJsonObject>();
	Filter->SetStringField(TEXT("op"), TEXT("AND"));
	FilterValues(*Filter, TEXT("gameDomainName"), {Domain});
	if (bLookup)
	{
		// Full-text candidates are not proof of identity. OnSearch compares the parsed GUID exactly.
		FilterValues(*Filter, TEXT("description"), {Item.Guid.ToString(EGuidFormats::DigitsWithHyphens)},
		             TEXT("MATCHES"));
	}
	else
	{
		FilterValues(*Filter, TEXT("nameStemmed"), {Request.Query}, TEXT("WILDCARD"));
		FilterValues(*Filter, TEXT("tag"), Request.Tags);
		FilterValues(*Filter, TEXT("categoryName"), Request.Categories);
	}

	const FString Sort = SortField(Request);
	const TSharedRef<FJsonObject> Order = MakeShared<FJsonObject>();
	Order->SetStringField(TEXT("direction"), Sort == TEXT("name") ? TEXT("ASC") : TEXT("DESC"));
	const TSharedRef<FJsonObject> SortBy = MakeShared<FJsonObject>();
	SortBy->SetObjectField(Sort, Order);
	const TSharedRef<FJsonObject> Variables = MakeShared<FJsonObject>();
	Variables->SetObjectField(TEXT("filter"), Filter);
	Variables->SetArrayField(TEXT("sort"), {MakeShared<FJsonValueObject>(SortBy)});
	Variables->SetNumberField(TEXT("offset"), bLookup ? 0 : Request.Page * Count);
	Variables->SetNumberField(TEXT("count"), Count);
	const FString Document =
	    FString(TEXT("query Search($filter:ModsFilter!,$sort:[ModsSort!],$offset:Int!,$count:Int!){")
	                TEXT("mods(filter:$filter,sort:$sort,offset:$offset,count:$count,viewUploaderHidden:false){")
	                    TEXT("totalCount nodes{")) +
	    ModFields + TEXT("}}}");
	Api(TEXT("/v2/graphql"), &FOperation::OnSearch, Query(Document, Variables));
}

void FOperation::OnSearch(const FJsonObject& Data)
{
	const TSharedPtr<FJsonObject> Mods = Object(Data, TEXT("mods"));
	const TArray<TSharedPtr<FJsonValue>>* Nodes = nullptr;
	FModProviderResult Result{};
	if (!Mods || !Mods->TryGetArrayField(TEXT("nodes"), Nodes) ||
	    !Mods->TryGetNumberField(TEXT("totalCount"), Result.Total) || Result.Total < 0)
	{
		Fail(TEXT("InvalidResponse"), TEXT("Malformed Nexus catalog page."));
		return;
	}
	const bool bLookup = Request.Operation != EModProviderOperation::Search;
	for (const TSharedPtr<FJsonValue>& Value : *Nodes)
	{
		const TSharedPtr<FJsonObject>* Node = nullptr;
		FModListing Match{};
		if (Value->TryGetObject(Node) && ParseMod(**Node, Domain, Context.Provider, Match) &&
		    (!bLookup || Match.Guid == Item.Guid))
		{
			Result.Items.Add(MoveTemp(Match));
		}
	}
	if (!bLookup)
	{
		Result.bSuccess = true;
		Finish(MoveTemp(Result));
		return;
	}
	if (Result.Total > Nodes->Num() || Result.Items.Num() > 1)
	{
		Fail(TEXT("UserActionRequired"), TEXT("Several Nexus records may match. Supply the exact mod page ID."),
		     Website());
		return;
	}
	if (Result.Items.IsEmpty())
	{
		if (Request.Operation == EModProviderOperation::Publish)
		{
			Fail(TEXT("UserActionRequired"), TEXT("Create or select the Nexus mod page and supply its ID."), Website());
		}
		else
		{
			Fail(TEXT("NotFound"), TEXT("No Nexus page declares this package GUID. Supply its mod page ID."));
		}
		return;
	}
	Item.ItemId = Result.Items[0].ItemId;
	ResolveItem();
}

void FOperation::ResolveItem()
{
	if (Request.Operation == EModProviderOperation::Publish)
	{
		Api(TEXT("/v3/games/") + Domain + TEXT("/mods/") + Item.ItemId, &FOperation::OnPublishTarget);
		return;
	}
	const FString* Game = Runtime.GameIds.Find(Domain);
	if (!Game)
	{
		ResolveGame();
		return;
	}
	const TSharedRef<FJsonObject> Variables = MakeShared<FJsonObject>();
	Variables->SetStringField(TEXT("game"), *Game);
	Variables->SetStringField(TEXT("mod"), Item.ItemId);
	Variables->SetBoolField(TEXT("files"), Request.Operation == EModProviderOperation::Download ||
	                                           Request.Operation == EModProviderOperation::Versions);
	const FString Document =
	    FString(TEXT("query Details($game:ID!,$mod:ID!,$files:Boolean!){mod(gameId:$game,modId:$mod){")) + ModFields +
	    TEXT("} modFiles(gameId:$game,modId:$mod) @include(if:$files){modId fileId name category version ")
	        TEXT("primary manager requirementsAlert date sizeInBytes totalDownloads changelogText description}}");
	Api(TEXT("/v2/graphql"), &FOperation::OnDetails, Query(Document, Variables));
}

void FOperation::OnDetails(const FJsonObject& Data)
{
	const TSharedPtr<FJsonObject> Node = Object(Data, TEXT("mod"));
	FModListing Record{};
	if (!Node || !ParseMod(*Node, Domain, Context.Provider, Record) || Record.ItemId != Item.ItemId)
	{
		Fail(TEXT("NotFound"), TEXT("No matching Nexus page was returned for this game."), Website());
		return;
	}
	if (Item.Guid.IsValid() && Record.Guid.IsValid() && Item.Guid != Record.Guid)
	{
		Fail(TEXT("IdentityMismatch"), TEXT("The Nexus page declares a different package GUID."));
		return;
	}
	if (!Record.Guid.IsValid())
	{
		Record.Guid = Item.Guid;
	}
	Record.bNative = Item.bNative;
	Item = MoveTemp(Record);
	if (Request.Operation != EModProviderOperation::Download && Request.Operation != EModProviderOperation::Versions)
	{
		Succeed();
		return;
	}
	const TArray<TSharedPtr<FJsonValue>>* Files = nullptr;
	if (!Data.TryGetArrayField(TEXT("modFiles"), Files))
	{
		Fail(TEXT("InvalidResponse"), TEXT("Nexus did not return the requested file versions."));
		return;
	}
	SelectFiles(*Files);
}
} // namespace Mod::Distribution::Nexus
