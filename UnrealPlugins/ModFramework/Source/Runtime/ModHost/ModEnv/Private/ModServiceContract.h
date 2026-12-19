// Copyright (c) 2026 Nelaric Contributors
/** @file ModServiceContract.h
 * @brief The authoring editor and runtime compile the same schema and
 * canonical signature rules.
 */
#pragma once

#include "ModContract.h"
#include "Dom/JsonObject.h"

namespace Mod::Env::Contract
{
/** @brief Decode trusted game-side metadata for adapter binding. Never
 * accept a catalog from a Mod.
 * @param Error Receives a diagnostic on failure.
 * @param Out Receives the decoded game catalog on success.
 * @param Source Compiled game metadata from the SDK producer.
 * @return True if the compiled catalog is complete and valid.
 */
bool ReadCatalog(const FJsonObject& Source, FGameCatalog& Out, FString& Error);
/** @brief Require the complete method projection of the published
 * interface, including order and value types.
 * @param Catalog Compiled game definitions.
 * @param Interface Candidate interface declared by a package.
 * @return True for the exact published projection.
 */
bool MatchesGame(const FGameCatalog& Catalog, const FServiceDesc& Interface);

/** @brief Hashes the canonical UTF-8 text with SHA-256 in the host or
 * authoring environment.
 */
using FHash = TFunctionRef<FString(const FString&)>;

/** @brief Validate and normalize a service in place before export or
 * admission.
 * @param Service Interface obtained from a game catalog or language tool.
 * @param Digest Canonical hash function, borrowed for this call.
 * @param Error Receives a diagnostic. Discard the description on failure.
 * @return True if all types are bounded and acyclic and all operation
 * signatures match.
 */
bool Finalize(FServiceDesc& Service, FHash Digest, FString& Error);

/** @brief Decode one embedded interface using an already checked outer
 * binding.
 * @param Interface Data-only interface object from the package or
 * authoring file.
 * @param Out Receives normalized declarations. The caller supplies Name,
 * TypeId, scope and Signature.
 * @param Digest Hash function used for exact projection matching.
 * @param Error Receives a diagnostic on failure.
 * @return False for unexpected fields, invalid identifiers, invalid types
 * or signature mismatch.
 */
bool Read(const FJsonObject& Interface, FServiceDesc& Out, FHash Digest, FString& Error);

/** @brief Encode only published signatures and value types.
 * @param Service A finalized contract.
 * @return Interface object with no implementation or code paths.
 */
TSharedRef<FJsonObject> Write(const FServiceDesc& Service);

/** @brief Check or rebind a v1 parameter block. The supplied projection
 * defines all byte widths.
 * @param Service Type catalog associated with the call.
 * @param Method Admitted operation.
 * @param bResult Selects the result instead of the arguments.
 * @param Bytes Owned copy. Discard it after a failed conversion.
 * @param Borrow Maps a game token into a temporary capability for the
 * receiving instance.
 * @return True for one exact, fully consumed block with all object
 * references approved.
 */
bool Project(const FServiceDesc& Service, const FOperationDesc& Method, bool bResult, TArray<uint8>& Bytes,
             TFunctionRef<bool(const FString&, uint64&)> Borrow);
} // namespace Mod::Env::Contract
