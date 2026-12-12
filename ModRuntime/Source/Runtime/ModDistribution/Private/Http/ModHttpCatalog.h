// Copyright (c) 2026 Nelaric Contributors
/** @file ModHttpCatalog.h
 * @brief Converts bounded HTTP response bodies to provider results without
 * accessing game-thread state.
 */
#pragma once

#include "ModHttpUrl.h"
#include "ModProvider.h"

namespace Mod::Distribution::Http
{
/** @brief Immutable instance data safe to copy into a catalog task. Never
 * includes user credentials.
 */
struct FCatalogContext
{
	/// Instance owning all returned records.
	FName Provider;

	/// Directory used to resolve relative resource URLs.
	FEndpoint Base;

	/// Optional selector for a catalog shared between games.
	FString GameId;
};

/** @brief Builds a terminal error result without copying remote response
 * bodies.
 * @pre Supply a fixed error code and a credential-free diagnostic.
 * @param Code Stable error category.
 * @param Message Diagnostic suitable for display by the host.
 * @return Terminal error with no downloaded file.
 */
inline FModProviderResult MakeFailure(FName Code, FString Message)
{
	FModProviderResult Result;
	Result.ErrorCode = Code;
	Result.Error = MoveTemp(Message);
	return Result;
}

/** @brief Validates a UTF-8 catalog and selects releases for the requested
 * operation.
 * @pre Supply the bounded body of a successful GET. The dispatcher has
 * checked the request shape.
 * @validation Validates identities, release metadata and URLs before
 * filtering and paging.
 * @failure Returns InvalidCatalog for malformed rows or NotFound for a
 * missing target.
 * @param Body HTTP message body.
 * @param Context Player and provider data scoped to this request.
 * @param Request Parameters for the current operation.
 * @return Matching catalog records or a decoding error.
 */
FModProviderResult QueryCatalog(const FCatalogContext& Context, const FModProviderRequest& Request,
                                const TArray<uint8>& Body);

/** @brief Encodes publishing metadata for the X-Mod-Listing header, with the
 * actual archive length.
 * @pre Size is the positive byte length of the file selected by the caller.
 * @validation Requires a declared GUID and valid dependency GUIDs.
 * @failure Returns an empty string for invalid metadata.
 * @param Context Player and provider data scoped to this request.
 * @param Request Parameters for the current operation.
 * @param Size Expected file size in bytes.
 */
FString EncodePublication(const FCatalogContext& Context, const FModProviderRequest& Request, int64 Size);

/** @brief Merges a successful PUT's optional JSON response into the
 * submitted listing.
 * @pre Listing has the actual upload size and a declared GUID.
 * @validation Rejects a conflicting identity or malformed fields. The
 * provider supplies the source instance.
 * @failure Reports InvalidResponse without repeating a successful upload.
 * @param Body HTTP message body.
 * @param Context Player and provider data scoped to this request.
 * @param Listing Listing metadata for the selected release.
 * @return Published listing or a service error.
 */
FModProviderResult ReadPublication(const FCatalogContext& Context, FModListing Listing, const TArray<uint8>& Body);
} // namespace Mod::Distribution::Http
