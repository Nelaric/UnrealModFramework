// Copyright (c) 2026 Nelaric Contributors
/** @file ModHttpCatalog.h
 * @brief Converts bounded HTTP response bodies to provider results without accessing game-thread state.
 */
#pragma once

#include "ModHttpUrl.h"
#include "ModProvider.h"

namespace Mod::Distribution::Http
{
/// Immutable instance data safe to copy into a catalog task. Never includes user credentials.
struct FCatalogContext
{
	/// Instance owning all returned records.
	FName Provider;

	/// Directory used to resolve relative resource URLs.
	FEndpoint Base;

	/// Optional selector for a catalog shared between games.
	FString GameId;
};

/** @brief Builds a terminal error result without copying remote response bodies.
 * @pre Supply a fixed error code and a credential-free diagnostic.
 */
inline FModProviderResult MakeFailure(FName Code, FString Message)
{
	FModProviderResult Result;
	Result.ErrorCode = Code;
	Result.Error = MoveTemp(Message);
	return Result;
}

/** @brief Validates a UTF-8 catalog and selects releases for the requested operation.
 * @pre Supply the bounded body of a successful GET. The dispatcher has checked the request shape.
 * @validation Validates identities, release metadata and URLs before filtering and paging.
 * @failure Returns InvalidCatalog for malformed rows or NotFound for a missing target.
 */
FModProviderResult QueryCatalog(const FCatalogContext& Context, const FModProviderRequest& Request,
                                const TArray<uint8>& Body);

/** @brief Encodes publishing metadata for the X-Mod-Listing header, with the actual archive length.
 * @pre Size is the positive byte length of the file selected by the caller.
 * @validation Requires a declared GUID and valid dependency GUIDs.
 * @failure Returns an empty string for invalid metadata.
 */
FString EncodePublication(const FCatalogContext& Context, const FModProviderRequest& Request, int64 Size);

/** @brief Merges a successful PUT's optional JSON response into the submitted listing.
 * @pre Listing has the actual upload size and a declared GUID.
 * @validation Rejects a conflicting identity or malformed fields. The provider supplies the source instance.
 * @failure Reports InvalidResponse without repeating a successful upload.
 */
FModProviderResult ReadPublication(const FCatalogContext& Context, FModListing Listing, const TArray<uint8>& Body);
} // namespace Mod::Distribution::Http
