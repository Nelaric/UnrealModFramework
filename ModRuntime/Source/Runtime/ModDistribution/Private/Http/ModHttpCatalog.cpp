// Copyright (c) 2026 Nelaric Contributors
/** @file ModHttpCatalog.cpp
 * @brief Handles the self-hosted catalog and publication protocol. All
 * queries operate on request-local data.
 */
#include "ModHttpCatalog.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/Base64.h"
#include "Misc/ComparisonUtility.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace Mod::Distribution::Http
{
namespace
{
TSharedPtr<FJsonValue> ReadJson(const TArray<uint8>& Body)
{
	if (Body.IsEmpty() || Body.Contains(0))
	{
		return {};
	}
	const int32 Start = Body.Num() >= 3 && Body[0] == 0xef && Body[1] == 0xbb && Body[2] == 0xbf ? 3 : 0;
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Body.GetData() + Start), Body.Num() - Start);
	const auto Reader = TJsonReaderFactory<>::Create(FString(Text.Length(), Text.Get()));
	TSharedPtr<FJsonValue> Root;
	if (!FJsonSerializer::Deserialize(Reader, Root))
	{
		return {};
	}
	return Root;
}

bool ReadText(const FJsonObject& Row, FStringView Key, FString& Out)
{
	return !Row.HasField(Key) || (Row.HasTypedField<EJson::String>(Key) && Row.TryGetStringField(Key, Out));
}

bool ReadStrings(const FJsonObject& Row, FStringView Key, TArray<FString>& Out)
{
	if (!Row.HasField(Key))
	{
		return true;
	}
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Row.TryGetArrayField(Key, Values))
	{
		return false;
	}
	Out.Reset(Values->Num());
	for (const TSharedPtr<FJsonValue>& Value : *Values)
	{
		if (!Value || Value->Type != EJson::String)
		{
			return false;
		}
		Out.Add(Value->AsString());
	}
	return true;
}

void WriteStrings(FJsonObject& Row, const TCHAR* Key, const TArray<FString>& Strings)
{
	TArray<TSharedPtr<FJsonValue>> Values;
	Values.Reserve(Strings.Num());
	for (const FString& Text : Strings)
	{
		Values.Add(MakeShared<FJsonValueString>(Text));
	}
	Row.SetArrayField(Key, MoveTemp(Values));
}

bool ReadCount(const FJsonObject& Row, FStringView Key, int64& Out)
{
	if (!Row.HasField(Key))
	{
		return true;
	}
	// JSON numbers are represented as doubles in UE. Refuse rounded or fractional byte lengths.
	double Number = 0;
	if (!Row.HasTypedField<EJson::Number>(Key) || !Row.TryGetNumberField(Key, Number) || !FMath::IsFinite(Number) ||
	    Number < 0 || Number > 9007199254740991.0)
	{
		return false;
	}
	Out = static_cast<int64>(Number);
	return static_cast<double>(Out) == Number;
}

bool ReadUrl(const FJsonObject& Row, FStringView Key, const FEndpoint& Base, FString& Out)
{
	if (!Row.HasField(Key))
	{
		return true;
	}
	FString Reference;
	if (!ReadText(Row, Key, Reference))
	{
		return false;
	}
	Out = Base.Resolve(Reference).Url;
	return Reference.IsEmpty() || !Out.IsEmpty();
}

bool ReadDependencies(const FJsonObject& Row, TArray<FGuid>& Out)
{
	if (!Row.HasField(TEXT("dependencies")))
	{
		return true;
	}
	TArray<FString> Dependencies;
	if (!ReadStrings(Row, TEXT("dependencies"), Dependencies))
	{
		return false;
	}
	Out.Reset(Dependencies.Num());
	for (const FString& Dependency : Dependencies)
	{
		FGuid Guid;
		if (!FGuid::Parse(Dependency, Guid) || !Guid.IsValid())
		{
			return false;
		}
		Out.Add(Guid);
	}
	return true;
}

// The same decoder accepts a partial publication response on top of the submitted record.
// A catalog row starts empty, so only an explicitly declared GUID can establish its identity.
bool ReadListing(const FCatalogContext& Context, const FJsonObject& Row, FModListing& Out)
{
	if (Row.HasField(TEXT("guid")))
	{
		FString Text;
		FGuid Guid;
		if (!ReadText(Row, TEXT("guid"), Text) || !FGuid::Parse(Text, Guid) || !Guid.IsValid() ||
		    (Out.Guid.IsValid() && Guid != Out.Guid))
		{
			return false;
		}
		Out.Guid = Guid;
	}
	if (!Out.Guid.IsValid() || !ReadText(Row, TEXT("itemId"), Out.ItemId))
	{
		return false;
	}
	Out.Provider = Context.Provider;
	if (Out.ItemId.IsEmpty())
	{
		Out.ItemId = Out.Guid.ToString(EGuidFormats::DigitsWithHyphensLower);
	}

	if (!ReadText(Row, TEXT("version"), Out.Version) || !ReadText(Row, TEXT("name"), Out.Name) ||
	    !ReadText(Row, TEXT("description"), Out.Description) || !ReadText(Row, TEXT("author"), Out.Author) ||
	    !ReadText(Row, TEXT("changelog"), Out.Changelog) || !ReadText(Row, TEXT("license"), Out.License) ||
	    !ReadText(Row, TEXT("updatedAt"), Out.UpdatedAt) || !ReadText(Row, TEXT("publishedAt"), Out.PublishedAt))
	{
		return false;
	}

	if (!ReadUrl(Row, TEXT("downloadUrl"), Context.Base, Out.DownloadUrl) ||
	    !ReadUrl(Row, TEXT("previewUrl"), Context.Base, Out.PreviewUrl) || !ReadStrings(Row, TEXT("tags"), Out.Tags) ||
	    !ReadStrings(Row, TEXT("categories"), Out.Categories) || !ReadStrings(Row, TEXT("platforms"), Out.Platforms) ||
	    !ReadDependencies(Row, Out.Dependencies))
	{
		return false;
	}

	// Accept both the catalog spelling and UE's reflected Boolean property name. A contradictory
	// declaration must not silently turn a native release into a content-only one.
	const bool bHasNative = Row.HasField(TEXT("native"));
	if (bHasNative &&
	    (!Row.HasTypedField<EJson::Boolean>(TEXT("native")) || !Row.TryGetBoolField(TEXT("native"), Out.bNative)))
	{
		return false;
	}
	if (Row.HasField(TEXT("bNative")))
	{
		bool bNative = false;
		if (!Row.HasTypedField<EJson::Boolean>(TEXT("bNative")) || !Row.TryGetBoolField(TEXT("bNative"), bNative) ||
		    (bHasNative && bNative != Out.bNative))
		{
			return false;
		}
		Out.bNative = bNative;
	}
	if (Row.HasField(TEXT("rating")) &&
	    (!Row.TryGetNumberField(TEXT("rating"), Out.Rating) || !FMath::IsFinite(Out.Rating)))
	{
		return false;
	}
	return ReadCount(Row, TEXT("size"), Out.Size) && ReadCount(Row, TEXT("downloads"), Out.Downloads) &&
	       ReadCount(Row, TEXT("subscribers"), Out.Subscribers);
}

bool Includes(const TArray<FString>& Values, const FString& Filter)
{
	return Values.ContainsByPredicate([&Filter](const FString& Value)
	                                  { return Value.Equals(Filter, ESearchCase::IgnoreCase); });
}

bool IncludesAll(const TArray<FString>& Values, const TArray<FString>& Filters)
{
	for (const FString& Filter : Filters)
	{
		if (!Includes(Values, Filter))
		{
			return false;
		}
	}
	return true;
}

bool MatchesQuery(const FModListing& Item, const FString& Query)
{
	if (Query.IsEmpty() || Item.Name.Contains(Query) || Item.Author.Contains(Query) ||
	    Item.Description.Contains(Query) || Item.ItemId.Contains(Query))
	{
		return true;
	}
	FGuid Guid;
	if (FGuid::Parse(Query, Guid) && Guid == Item.Guid)
	{
		return true;
	}
	auto Matches = [&Query](const FString& Value) { return Value.Contains(Query); };
	return Item.Tags.ContainsByPredicate(Matches) || Item.Categories.ContainsByPredicate(Matches);
}

bool MatchesRequest(const FModListing& Item, const FModProviderRequest& Request)
{
	const FModListing& Target = Request.Listing;
	if ((Target.Guid.IsValid() && Target.Guid != Item.Guid) ||
	    (!Target.ItemId.IsEmpty() && !Target.ItemId.Equals(Item.ItemId, ESearchCase::CaseSensitive)) ||
	    (!Target.Version.IsEmpty() && !Target.Version.Equals(Item.Version, ESearchCase::CaseSensitive)))
	{
		return false;
	}

	if (!Request.Platform.IsEmpty() && !Item.Platforms.IsEmpty() && !Includes(Item.Platforms, Request.Platform))
	{
		return false;
	}
	return IncludesAll(Item.Tags, Request.Tags) && IncludesAll(Item.Categories, Request.Categories) &&
	       MatchesQuery(Item, Request.Query);
}

int32 CompareReleases(const FModListing& A, const FModListing& B)
{
	// Natural numeric components put 1.10.0 after 1.9.0 without imposing a new version syntax.
	const int32 Order = UE::ComparisonUtility::CompareNaturalOrder(A.Version, B.Version);
	return Order == 0 ? A.UpdatedAt.Compare(B.UpdatedAt) : Order;
}

/** @brief Sort once after selecting a release per GUID. Ties retain the
 * server's stable catalog order.
 */
struct FCatalogOrder
{
	FString Field;
	bool bDescending;

	explicit FCatalogOrder(const FModProviderRequest& Request) : Field(Request.Sort.TrimStartAndEnd().ToLower())
	{
		const bool bExplicitAscending = Field.RemoveFromStart(TEXT("+"));
		const bool bExplicitDescending = Field.RemoveFromStart(TEXT("-"));
		if (Field.IsEmpty())
		{
			Field = Request.Operation == EModProviderOperation::Versions ? TEXT("version") : TEXT("name");
		}
		bDescending = bExplicitDescending || (!bExplicitAscending && Field != TEXT("name") && Field != TEXT("author"));
	}

	int32 Compare(const FModListing& A, const FModListing& B) const
	{
		if (Field == TEXT("version"))
		{
			return CompareReleases(A, B);
		}
		if (Field == TEXT("downloads") || Field == TEXT("popular"))
		{
			return A.Downloads < B.Downloads ? -1 : (A.Downloads > B.Downloads ? 1 : 0);
		}
		if (Field == TEXT("subscribers"))
		{
			return A.Subscribers < B.Subscribers ? -1 : (A.Subscribers > B.Subscribers ? 1 : 0);
		}
		if (Field == TEXT("size"))
		{
			return A.Size < B.Size ? -1 : (A.Size > B.Size ? 1 : 0);
		}
		if (Field == TEXT("rating"))
		{
			return A.Rating < B.Rating ? -1 : (A.Rating > B.Rating ? 1 : 0);
		}
		if (Field == TEXT("updatedat") || Field == TEXT("updated"))
		{
			return A.UpdatedAt.Compare(B.UpdatedAt);
		}
		if (Field == TEXT("publishedat") || Field == TEXT("newest"))
		{
			return A.PublishedAt.Compare(B.PublishedAt);
		}
		if (Field == TEXT("author"))
		{
			return A.Author.Compare(B.Author, ESearchCase::IgnoreCase);
		}
		return A.Name.Compare(B.Name, ESearchCase::IgnoreCase);
	}

	bool operator()(const FModListing& A, const FModListing& B) const
	{
		const int32 Order = Compare(A, B);
		return bDescending ? Order > 0 : Order < 0;
	}
};

/** @brief Collects compatible releases before applying pagination. An opaque
 * item ID cannot select two GUIDs.
 */
struct FCatalogSelection
{
	const FCatalogContext& Context;
	const FModProviderRequest& Request;
	TArray<FModListing> Items;
	TMap<FGuid, int32> Latest;
	FGuid SelectedGuid;

	bool Consider(const FJsonObject& Row)
	{
		FString GameId;
		FString GameVersion;
		TArray<FString> Versions;
		if (!ReadText(Row, TEXT("gameId"), GameId) || !ReadText(Row, TEXT("gameVersion"), GameVersion) ||
		    !ReadStrings(Row, TEXT("gameVersions"), Versions))
		{
			return false;
		}
		if (!GameVersion.IsEmpty())
		{
			Versions.Add(MoveTemp(GameVersion));
		}
		if ((!Context.GameId.IsEmpty() && !GameId.IsEmpty() && Context.GameId != GameId) ||
		    (!Request.GameVersion.IsEmpty() && !Versions.IsEmpty() && !Includes(Versions, Request.GameVersion)))
		{
			return true;
		}

		FModListing Item;
		if (!ReadListing(Context, Row, Item))
		{
			return false;
		}
		if (Request.Operation == EModProviderOperation::CheckConnection || !MatchesRequest(Item, Request))
		{
			return true;
		}
		if (Request.Operation != EModProviderOperation::Search)
		{
			if (SelectedGuid.IsValid() && SelectedGuid != Item.Guid)
			{
				return false;
			}
			SelectedGuid = Item.Guid;
		}

		if (Request.Operation == EModProviderOperation::Versions)
		{
			Items.Add(MoveTemp(Item));
			return true;
		}
		if (const int32* Index = Latest.Find(Item.Guid))
		{
			if (CompareReleases(Item, Items[*Index]) > 0)
			{
				Items[*Index] = MoveTemp(Item);
			}
			return true;
		}
		Latest.Add(Item.Guid, Items.Num());
		Items.Add(MoveTemp(Item));
		return true;
	}

	FModProviderResult Finish()
	{
		if (Items.IsEmpty() && Request.Operation != EModProviderOperation::Search &&
		    Request.Operation != EModProviderOperation::CheckConnection)
		{
			return MakeFailure(TEXT("NotFound"), TEXT("No compatible release matched the requested mod."));
		}

		FModProviderResult Result;
		Result.bSuccess = true;
		Result.Total = Items.Num();
		if (Request.Operation == EModProviderOperation::Search || Request.Operation == EModProviderOperation::Versions)
		{
			Items.StableSort(FCatalogOrder(Request));
			const int64 Limit = FMath::Max(1, Request.PageSize);
			const int64 Start = Limit * FMath::Max(0, Request.Page);
			const int64 End = FMath::Min<int64>(Start + Limit, Items.Num());
			for (int64 Index = Start; Index < End; ++Index)
			{
				Result.Items.Add(MoveTemp(Items[static_cast<int32>(Index)]));
			}
		}
		else
		{
			Result.Items = MoveTemp(Items);
		}
		return Result;
	}
};
} // namespace

FModProviderResult QueryCatalog(const FCatalogContext& Context, const FModProviderRequest& Request,
                                const TArray<uint8>& Body)
{
	const TSharedPtr<FJsonValue> Root = ReadJson(Body);
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (!Root || (!Root->TryGetArray(Rows) &&
	              (!Root->TryGetObject(Object) || !(*Object)->TryGetArrayField(TEXT("items"), Rows))))
	{
		return MakeFailure(TEXT("InvalidCatalog"), TEXT("Catalog.json must contain an array of items."));
	}

	FCatalogSelection Selection{Context, Request, {}, {}, {}};
	for (int32 Index = 0; Index < Rows->Num(); ++Index)
	{
		const TSharedPtr<FJsonValue>& Row = (*Rows)[Index];
		if (!Row || !Row->TryGetObject(Object) || !Selection.Consider(**Object))
		{
			return MakeFailure(TEXT("InvalidCatalog"),
			                   FString::Printf(TEXT("Invalid or ambiguous catalog entry at index %d."), Index));
		}
	}
	return Selection.Finish();
}

FString EncodePublication(const FCatalogContext& Context, const FModProviderRequest& Request, int64 Size)
{
	const FModListing& Item = Request.Listing;
	if (!Item.Guid.IsValid())
	{
		return {};
	}
	TArray<FString> Dependencies;
	for (const FGuid& Guid : Item.Dependencies)
	{
		if (!Guid.IsValid())
		{
			return {};
		}
		Dependencies.Add(Guid.ToString(EGuidFormats::DigitsWithHyphensLower));
	}

	// Keep the upload source, server-managed counters and potentially signed download URL out of the header.
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("guid"), Item.Guid.ToString(EGuidFormats::DigitsWithHyphensLower));
	Json->SetStringField(TEXT("itemId"), Item.ItemId);
	Json->SetStringField(TEXT("version"), Item.Version);
	Json->SetStringField(TEXT("name"), Item.Name);
	Json->SetStringField(TEXT("description"), Item.Description);
	Json->SetStringField(TEXT("author"), Item.Author);
	Json->SetStringField(TEXT("previewUrl"), Item.PreviewUrl);
	Json->SetStringField(TEXT("changelog"), Item.Changelog);
	Json->SetStringField(TEXT("license"), Item.License);
	WriteStrings(*Json, TEXT("tags"), Item.Tags);
	WriteStrings(*Json, TEXT("categories"), Item.Categories);
	WriteStrings(*Json, TEXT("platforms"), Item.Platforms);
	WriteStrings(*Json, TEXT("dependencies"), Dependencies);
	Json->SetNumberField(TEXT("size"), static_cast<double>(Size));
	Json->SetBoolField(TEXT("native"), Item.bNative);
	Json->SetStringField(TEXT("gameId"), Context.GameId);
	Json->SetStringField(TEXT("gameVersion"), Request.GameVersion);
	Json->SetStringField(TEXT("visibility"), Request.Visibility);

	FString Text;
	const auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
	return FJsonSerializer::Serialize(Json, Writer) ? FBase64::Encode(Text) : FString();
}

FModProviderResult ReadPublication(const FCatalogContext& Context, FModListing Listing, const TArray<uint8>& Body)
{
	if (!Body.IsEmpty())
	{
		const TSharedPtr<FJsonValue> Root = ReadJson(Body);
		const TSharedPtr<FJsonObject>* Object = nullptr;
		const FString Version = Listing.Version;
		const int64 Size = Listing.Size;
		if (!Root || !Root->TryGetObject(Object) || !ReadListing(Context, **Object, Listing) ||
		    (!Version.IsEmpty() && !Listing.Version.Equals(Version, ESearchCase::CaseSensitive)) ||
		    Listing.Size != Size)
		{
			return MakeFailure(TEXT("InvalidResponse"), TEXT("The server returned an invalid publication record."));
		}
	}
	Listing.Provider = Context.Provider;
	if (Listing.ItemId.IsEmpty())
	{
		Listing.ItemId = Listing.Guid.ToString(EGuidFormats::DigitsWithHyphensLower);
	}
	FModProviderResult Result;
	Result.bSuccess = true;
	Result.Total = 1;
	Result.Items.Add(MoveTemp(Listing));
	return Result;
}
} // namespace Mod::Distribution::Http
