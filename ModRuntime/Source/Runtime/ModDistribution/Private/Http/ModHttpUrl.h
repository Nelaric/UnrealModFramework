// Copyright (c) 2026 Nelaric Contributors
/** @file ModHttpUrl.h
 * @brief Defines the URL trust boundary shared by catalog parsing,
 * authorization and streaming.
 */
#pragma once

#include "Containers/UnrealString.h"

/** @brief Private HTTP transport and catalog implementation. URL operations
 * are independent of the game thread.
 */
namespace Mod::Distribution::Http
{
/** @brief An absolute HTTP(S) URL and its comparison origin. An empty URL
 * denotes a rejected input.
 * @invariant Parse and Resolve preserve escaped request paths and queries,
 * including signed download URLs.
 */
struct FEndpoint
{
	/** @brief Original ASCII URL, with no credentials, fragments, raw spaces or
	 * control characters.
	 */
	FString Url;

	/** @brief Lower-case scheme and host with a canonical port, independent of
	 * the path and query.
	 */
	FString Origin;

	/** @brief Parses an absolute HTTP(S) URL, returning an empty endpoint on
	 * malformed or ambiguous input.
	 * @validation Checks the authority separately from the path to prevent
	 * host-prefix and userinfo confusion.
	 * @param Address Configured HTTP or HTTPS address.
	 * @return Parsed endpoint, empty for invalid input.
	 */
	static FEndpoint Parse(const FString& Address);

	/** @brief Resolves an absolute, root-relative or directory-relative URL
	 * against this configured directory.
	 * @validation Rejects scheme-relative references and HTTPS downgrades. An
	 * empty base permits absolute URLs.
	 * @failure Returns an empty endpoint.
	 * @param Reference Absolute or relative resource location.
	 * @return Resolved endpoint, empty for an invalid resource.
	 */
	FEndpoint Resolve(const FString& Reference) const;

	/** @brief Tests the final URL reported by UE before consuming a response.
	 * @pre This endpoint is a valid initial request target.
	 * @validation Only accepts the original origin, including the scheme and
	 * effective port.
	 * @param EffectiveUrl Actual response location after redirects.
	 * @return True if this response belongs to the permitted origin.
	 */
	bool AcceptsResponse(const FString& EffectiveUrl) const;

	/** @brief Tests whether the configured trust anchor may supply credentials
	 * to this endpoint.
	 * @validation Both origins must be identical and use TLS.
	 * @param Trusted Origin authorized to receive credentials.
	 * @return True when the origin may receive the credential.
	 */
	bool CanAuthenticateWith(const FEndpoint& Trusted) const;
};
} // namespace Mod::Distribution::Http
