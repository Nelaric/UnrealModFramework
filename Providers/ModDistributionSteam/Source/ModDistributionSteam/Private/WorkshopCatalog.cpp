// Copyright (c) 2026 Nelaric Contributors
/** @file WorkshopCatalog.cpp
 * @brief Maps Steam Workshop items to UMF listings and builds updates.
 * @details Developer metadata carries the actual GUID. Search keys index
 * that metadata, and the UMF tag selects items on user-list queries.
 */
#include "WorkshopCatalog.h"

#include "Dom/JsonObject.h"
#include "Misc/DateTime.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace Mod::Distribution::Steam
{
static constexpr char FrameworkTag[] = "UMF";
static constexpr char GuidKey[] = "UMF_Guid";
static constexpr char CategoryKey[] = "UMF_Category";
static constexpr char PlatformKey[] = "UMF_Platform";
static constexpr char GameVersionKey[] = "UMF_GameVersion";

static EUGCQuery SearchOrder(const FModProviderRequest& Request)
{
	const FString& Sort = Request.Sort;
	if (Sort.Equals(TEXT("Updated"), ESearchCase::IgnoreCase))
	{
		return k_EUGCQuery_RankedByLastUpdatedDate;
	}
	if (Sort.Equals(TEXT("Newest"), ESearchCase::IgnoreCase) || Sort.Equals(TEXT("Published"), ESearchCase::IgnoreCase))
	{
		return k_EUGCQuery_RankedByPublicationDate;
	}
	if (Sort.Equals(TEXT("Popular"), ESearchCase::IgnoreCase) || Sort.Equals(TEXT("Subscribers"), ESearchCase::IgnoreCase))
	{
		return k_EUGCQuery_RankedByTotalUniqueSubscriptions;
	}
	if (Sort.Equals(TEXT("Trending"), ESearchCase::IgnoreCase))
	{
		return k_EUGCQuery_RankedByTrend;
	}
	if (Request.Query.IsEmpty() || Sort.Equals(TEXT("Rating"), ESearchCase::IgnoreCase))
	{
		return k_EUGCQuery_RankedByVote;
	}
	return k_EUGCQuery_RankedByTextSearch;
}

static bool ApplyFilters(ISteamUGC& UGC, UGCQueryHandle_t Query, const FModProviderRequest& Request)
{
	if (!UGC.AddRequiredTag(Query, FrameworkTag))
	{
		return false;
	}
	if (Request.Listing.Guid.IsValid())
	{
		const FString Guid = Request.Listing.Guid.ToString(EGuidFormats::DigitsWithHyphensLower);
		if (!UGC.AddRequiredKeyValueTag(Query, GuidKey, TCHAR_TO_UTF8(*Guid)))
		{
			return false;
		}
	}
	// Resolving a target must also find a previous release during an update.
	if (Request.Operation != EModProviderOperation::Search)
	{
		return true;
	}
	if (!Request.Query.IsEmpty() && !UGC.SetSearchText(Query, TCHAR_TO_UTF8(*Request.Query)))
	{
		return false;
	}
	for (const FString& Tag : Request.Tags)
	{
		if (!UGC.AddRequiredTag(Query, TCHAR_TO_UTF8(*Tag)))
		{
			return false;
		}
	}
	for (const FString& Category : Request.Categories)
	{
		if (!UGC.AddRequiredKeyValueTag(Query, CategoryKey, TCHAR_TO_UTF8(*Category)))
		{
			return false;
		}
	}
	if (!Request.Platform.IsEmpty() &&
	    !UGC.AddRequiredKeyValueTag(Query, PlatformKey, TCHAR_TO_UTF8(*Request.Platform)))
	{
		return false;
	}

	return Request.GameVersion.IsEmpty() ||
	       UGC.AddRequiredKeyValueTag(Query, GameVersionKey, TCHAR_TO_UTF8(*Request.GameVersion));
}

UGCQueryHandle_t OpenCatalogQuery(ISteamUGC& UGC, AppId_t AppId, const FModProviderRequest& Request, uint32 Page)
{
	const EUGCQuery Order = Request.Operation == EModProviderOperation::Search ? SearchOrder(Request)
	                                                                         : k_EUGCQuery_RankedByVote;
	const UGCQueryHandle_t Query =
	    UGC.CreateQueryAllUGCRequest(Order, k_EUGCMatchingUGCType_Items_ReadyToUse, k_uAppIdInvalid, AppId, Page);
	if (Query != k_UGCQueryHandleInvalid && !ApplyFilters(UGC, Query, Request))
	{
		UGC.ReleaseQueryUGCRequest(Query);
		return k_UGCQueryHandleInvalid;
	}
	return Query;
}

UGCQueryHandle_t OpenSubscriptions(ISteamUGC& UGC, AppId_t AppId, CSteamID User, uint32 Page)
{
	const UGCQueryHandle_t Query = UGC.CreateQueryUserUGCRequest(
	    User.GetAccountID(), k_EUserUGCList_Subscribed, k_EUGCMatchingUGCType_Items_ReadyToUse,
	    k_EUserUGCListSortOrder_SubscriptionDateDesc, k_uAppIdInvalid, AppId, Page);
	if (Query != k_UGCQueryHandleInvalid && !UGC.AddRequiredTag(Query, FrameworkTag))
	{
		UGC.ReleaseQueryUGCRequest(Query);
		return k_UGCQueryHandleInvalid;
	}
	return Query;
}

static bool ReadMetadata(const char* Metadata, FModListing& Out)
{
	TSharedPtr<FJsonObject> Object;
	const FString Json = UTF8_TO_TCHAR(Metadata);
	FString Guid;
	TArray<FString> Dependencies;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object) || !Object.IsValid() ||
	    !Object->TryGetStringField(TEXT("Guid"), Guid) || !FGuid::Parse(Guid, Out.Guid) || !Out.Guid.IsValid() ||
	    !Object->TryGetStringField(TEXT("Version"), Out.Version) || Out.Version.IsEmpty() ||
	    !Object->TryGetBoolField(TEXT("Native"), Out.bNative) ||
	    !Object->TryGetStringArrayField(TEXT("Dependencies"), Dependencies) ||
	    !Object->TryGetStringArrayField(TEXT("Platforms"), Out.Platforms) ||
	    !Object->TryGetStringArrayField(TEXT("Categories"), Out.Categories))
	{
		return false;
	}
	for (const FString& Text : Dependencies)
	{
		FGuid Dependency;
		if (!FGuid::Parse(Text, Dependency) || !Dependency.IsValid() || Dependency == Out.Guid)
		{
			return false;
		}
		Out.Dependencies.AddUnique(Dependency);
	}

	Object->TryGetStringField(TEXT("Author"), Out.Author);
	Object->TryGetStringField(TEXT("License"), Out.License);
	Object->TryGetStringField(TEXT("Changelog"), Out.Changelog);
	return true;
}

bool ReadListing(ISteamUGC& UGC, UGCQueryHandle_t Query, uint32 Index, const SteamUGCDetails_t& Details,
                 FModListing& Out)
{
	char Metadata[k_cchDeveloperMetadataMax + 1]{};
	if (Details.m_nPublishedFileId == k_PublishedFileIdInvalid || Details.m_eFileType != k_EWorkshopFileTypeCommunity ||
	    Details.m_bBanned || !UGC.GetQueryUGCMetadata(Query, Index, Metadata, sizeof(Metadata)) ||
	    !ReadMetadata(Metadata, Out))
	{
		return false;
	}

	Out.ItemId = LexToString(Details.m_nPublishedFileId);
	Out.Name = UTF8_TO_TCHAR(Details.m_rgchTitle);
	Out.Description = UTF8_TO_TCHAR(Details.m_rgchDescription);
	if (Out.Author.IsEmpty())
	{
		Out.Author = LexToString(Details.m_ulSteamIDOwner);
	}
	Out.UpdatedAt = FDateTime::FromUnixTimestamp(Details.m_rtimeUpdated).ToIso8601();
	Out.PublishedAt = FDateTime::FromUnixTimestamp(Details.m_rtimeCreated).ToIso8601();
	Out.Size = Details.m_nFileSize;
	Out.Rating = Details.m_flScore;

	// Steam supplies subscriptions and a vote score, but no download count.
	Out.Downloads = -1;
	uint64 Subscribers = 0;
	Out.Subscribers = UGC.GetQueryUGCStatistic(Query, Index, k_EItemStatistic_NumSubscriptions, &Subscribers)
	                      ? static_cast<int64>(Subscribers)
	                      : -1;

	char Preview[k_cchPublishedFileURLMax]{};
	if (UGC.GetQueryUGCPreviewURL(Query, Index, Preview, sizeof(Preview)))
	{
		Out.PreviewUrl = UTF8_TO_TCHAR(Preview);
	}
	const uint32 Count = UGC.GetQueryUGCNumTags(Query, Index);
	for (uint32 TagIndex = 0; TagIndex < Count; ++TagIndex)
	{
		char Tag[k_cchTagListMax]{};
		if (UGC.GetQueryUGCTag(Query, Index, TagIndex, Tag, sizeof(Tag)) && FCStringAnsi::Stricmp(Tag, FrameworkTag))
		{
			Out.Tags.Emplace(UTF8_TO_TCHAR(Tag));
		}
	}
	return true;
}

static TArray<TSharedPtr<FJsonValue>> WriteStrings(const TArray<FString>& Strings)
{
	TArray<TSharedPtr<FJsonValue>> Values;
	Values.Reserve(Strings.Num());
	for (const FString& Text : Strings)
	{
		Values.Add(MakeShared<FJsonValueString>(Text));
	}
	return Values;
}

static bool WriteMetadata(const FModListing& Listing, FString& Metadata)
{
	TArray<FString> Dependencies;
	for (const FGuid& Dependency : Listing.Dependencies)
	{
		if (!Dependency.IsValid() || Dependency == Listing.Guid)
		{
			return false;
		}
		Dependencies.AddUnique(Dependency.ToString(EGuidFormats::DigitsWithHyphensLower));
	}

	const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
	Object->SetStringField(TEXT("Guid"), Listing.Guid.ToString(EGuidFormats::DigitsWithHyphensLower));
	Object->SetStringField(TEXT("Version"), Listing.Version);
	Object->SetStringField(TEXT("Author"), Listing.Author);
	Object->SetStringField(TEXT("License"), Listing.License);
	Object->SetStringField(TEXT("Changelog"), Listing.Changelog);
	Object->SetBoolField(TEXT("Native"), Listing.bNative);
	Object->SetArrayField(TEXT("Categories"), WriteStrings(Listing.Categories));
	Object->SetArrayField(TEXT("Platforms"), WriteStrings(Listing.Platforms));
	Object->SetArrayField(TEXT("Dependencies"), WriteStrings(Dependencies));

	const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Metadata);
	return FJsonSerializer::Serialize(Object, Writer) &&
	       FTCHARToUTF8(*Metadata).Length() < static_cast<int32>(k_cchDeveloperMetadataMax);
}

static bool ReadVisibility(const FString& Text, TOptional<ERemoteStoragePublishedFileVisibility>& Visibility)
{
	if (Text.IsEmpty())
	{
		return true;
	}
	if (Text.Equals(TEXT("Public"), ESearchCase::IgnoreCase))
	{
		Visibility = k_ERemoteStoragePublishedFileVisibilityPublic;
	}
	else if (Text.Equals(TEXT("Private"), ESearchCase::IgnoreCase))
	{
		Visibility = k_ERemoteStoragePublishedFileVisibilityPrivate;
	}
	else if (Text.Equals(TEXT("FriendsOnly"), ESearchCase::IgnoreCase) ||
	         Text.Equals(TEXT("Friends"), ESearchCase::IgnoreCase))
	{
		Visibility = k_ERemoteStoragePublishedFileVisibilityFriendsOnly;
	}
	else if (Text.Equals(TEXT("Unlisted"), ESearchCase::IgnoreCase))
	{
		Visibility = k_ERemoteStoragePublishedFileVisibilityUnlisted;
	}
	else
	{
		return false;
	}
	return true;
}

static bool ValidKeyValues(const TArray<FString>& Values)
{
	for (const FString& Text : Values)
	{
		if (Text.IsEmpty() || FTCHARToUTF8(*Text).Length() > 255)
		{
			return false;
		}
	}
	return true;
}

bool PreparePublication(FModProviderRequest& Request, FPublication& Out)
{
	FModListing& Listing = Request.Listing;
	if (!Listing.Guid.IsValid() || Listing.Version.IsEmpty() || Listing.Name.IsEmpty() ||
	    FTCHARToUTF8(*Listing.Name).Length() >= static_cast<int32>(k_cchPublishedDocumentTitleMax) ||
	    FTCHARToUTF8(*Listing.Description).Length() >= static_cast<int32>(k_cchPublishedDocumentDescriptionMax) ||
	    !ReadVisibility(Request.Visibility, Out.Visibility))
	{
		return false;
	}

	for (const FString& Tag : Request.Tags)
	{
		Listing.Tags.AddUnique(Tag);
	}
	for (const FString& Category : Request.Categories)
	{
		Listing.Categories.AddUnique(Category);
	}
	if (!Request.Platform.IsEmpty() && Listing.Platforms.IsEmpty())
	{
		Listing.Platforms.Add(Request.Platform);
	}

	int64 TagBytes = sizeof(FrameworkTag);
	for (const FString& Tag : Listing.Tags)
	{
		if (Tag.IsEmpty() || Tag.Contains(TEXT(",")))
		{
			return false;
		}
		TagBytes += 1 + FTCHARToUTF8(*Tag).Length();
	}

	// Steam permits 100 key-value pairs, including the GUID and game version.
	const int32 NumKeys = 1 + Listing.Categories.Num() + Listing.Platforms.Num() + !Request.GameVersion.IsEmpty();
	return TagBytes <= k_cchTagListMax && NumKeys <= 100 && FTCHARToUTF8(*Request.GameVersion).Length() <= 255 &&
	       ValidKeyValues(Listing.Categories) && ValidKeyValues(Listing.Platforms) && WriteMetadata(Listing, Out.Metadata);
}

static bool SetTags(ISteamUGC& UGC, UGCUpdateHandle_t Update, const TArray<FString>& Tags)
{
	// Keep the converted buffers alive until Steam has copied every tag.
	TArray<TUniquePtr<FTCHARToUTF8>> Storage;
	TArray<const char*> Pointers;
	Pointers.Add(FrameworkTag);
	for (const FString& Tag : Tags)
	{
		if (!Tag.Equals(TEXT("UMF"), ESearchCase::IgnoreCase))
		{
			Storage.Add(MakeUnique<FTCHARToUTF8>(*Tag));
			Pointers.Add(Storage.Last()->Get());
		}
	}
	const SteamParamStringArray_t Array{Pointers.GetData(), Pointers.Num()};
	return UGC.SetItemTags(Update, &Array);
}

static bool SetSearchKeys(ISteamUGC& UGC, UGCUpdateHandle_t Update, const FModProviderRequest& Request)
{
	// Limit replacement to keys owned by this provider.
	for (const char* Key : {GuidKey, PlatformKey, CategoryKey, GameVersionKey})
	{
		if (!UGC.RemoveItemKeyValueTags(Update, Key))
		{
			return false;
		}
	}
	const FModListing& Listing = Request.Listing;
	for (const FString& Category : Listing.Categories)
	{
		if (!UGC.AddItemKeyValueTag(Update, CategoryKey, TCHAR_TO_UTF8(*Category)))
		{
			return false;
		}
	}
	for (const FString& Platform : Listing.Platforms)
	{
		if (!UGC.AddItemKeyValueTag(Update, PlatformKey, TCHAR_TO_UTF8(*Platform)))
		{
			return false;
		}
	}
	const FString Guid = Listing.Guid.ToString(EGuidFormats::DigitsWithHyphensLower);
	return UGC.AddItemKeyValueTag(Update, GuidKey, TCHAR_TO_UTF8(*Guid)) &&
	       (Request.GameVersion.IsEmpty() ||
	        UGC.AddItemKeyValueTag(Update, GameVersionKey, TCHAR_TO_UTF8(*Request.GameVersion)));
}

bool ApplyPublication(ISteamUGC& UGC, UGCUpdateHandle_t Update, const FModProviderRequest& Request,
                      const FPublication& Publication, const FString& Folder)
{
	const FModListing& Listing = Request.Listing;
	return UGC.SetItemTitle(Update, TCHAR_TO_UTF8(*Listing.Name)) &&
	       UGC.SetItemDescription(Update, TCHAR_TO_UTF8(*Listing.Description)) &&
	       UGC.SetItemMetadata(Update, TCHAR_TO_UTF8(*Publication.Metadata)) &&
	       (!Publication.Visibility.IsSet() || UGC.SetItemVisibility(Update, Publication.Visibility.GetValue())) &&
	       SetTags(UGC, Update, Listing.Tags) && SetSearchKeys(UGC, Update, Request) &&
	       UGC.SetItemContent(Update, TCHAR_TO_UTF8(*Folder));
}
} // namespace Mod::Distribution::Steam
