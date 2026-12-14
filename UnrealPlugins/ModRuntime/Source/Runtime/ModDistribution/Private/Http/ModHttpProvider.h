// Copyright (c) 2026 Nelaric Contributors
/** @file ModHttpProvider.h
 * @brief Registers HTTP adapters and defines the static catalog protocol.
 */
//
// HttpCatalog reads GET <BaseUrl>/Catalog.json. Http also accepts an absolute Listing.DownloadUrl
// without a catalog. Reserve the absolute Request.FilePath exclusively for one immutable release.
// After interruption, retry with the same path to resume. Only a successful result is installable.
//
// A catalog is UTF-8 JSON with an items array (a bare array also works). Use one row per version.
// Example: {"items":[{"guid":"9b273ff2-38cc-4c1b-b307-67682d9ef905","itemId":"42","version":"1.2.0",
// "name":"Trees","downloadUrl":"files/trees-1.2.0.umod","platforms":["Win64"],"native":false}]}.
// A valid guid is mandatory. The canonical GUID is the default itemId. The instance sets provider.
// Other optional fields match FModListing in lower camel case: description, author, previewUrl,
// changelog, license, updatedAt, publishedAt (UTC ISO 8601), tags, categories, size (bytes), downloads,
// subscribers, rating and dependencies (GUID strings). URLs may be absolute or relative to BaseUrl.
// Optional gameId and gameVersions restrict applicability. Empty compatibility lists mean all.
//
// Search returns the newest matching version per GUID. Versions returns matching releases newest first.
// Sort by name, author, version, updatedAt, publishedAt, size, downloads, subscribers or rating.
// Prefix with '+' or '-' for explicit ascending or descending order. Pages are zero-based.
//
// UploadUrl enables idempotent PUT of the archive as application/octet-stream. X-Mod-Listing carries
// base64-encoded UTF-8 JSON metadata including visibility. Return 2xx with an optional JSON listing
// (a partial object such as {"itemId":"42"} suffices). Serve the final upload URL without redirects.
// Only a configured HTTPS origin can receive a bearer token. Public file hosts need no credentials.
#pragma once

/** @brief Game-thread hooks owned by the distribution module. No
 * HTTP-specific types enter the public registry.
 */
namespace Mod::Distribution
{
/** @brief Registers HttpCatalog and Http factories during startup.
 * @pre Call on the game thread after the registry is ready.
 * @failure Existing registrations remain owned by their original providers.
 */
void RegisterHttpProviders();

/** @brief Retires the factories and cancels outstanding HTTP work before
 * unloading the module.
 * @pre Call on the game thread while the registry and HTTP module are still
 * available.
 * @post No provider callbacks remain pending.
 */
void UnregisterHttpProviders();
} // namespace Mod::Distribution
