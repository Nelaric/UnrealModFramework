// Copyright (c) 2026 Nelaric Contributors
/** @file HostContentExporter.h
 * @brief Captures versioned host content observations in the existing Editor
 * metadata transaction.
 */
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

class FJsonObject;
class IAssetRegistry;

/** @brief Editor-only collection of native schemas, project assets and
 * rendering requirements for SDK generation.
 */
namespace Mod::ExportCodeGenerator::HostContent
{
/** @brief Read the host developer's cross-platform SDK policy.
 * @return True only for a project that enabled portable Mod content.
 */
bool IsEnabled();

/** @brief Adds an Editor snapshot for MHT to bind to the generated game API
 * contract.
 * @param Registry Asset registry scanned by Blueprint discovery.
 * @param Roots Project and external plugin roots used for Blueprints.
 * The catalog also includes mounted runtime engine plugin content.
 * @param Document Blueprint snapshot receiving hostContentContract on
 * success.
 * @param OutError Receives a diagnostic on failure.
 * @pre Called on the game thread after the host assets have been saved and
 * scanned.
 * @validation Checks required engine versions, native script identities and
 * registry availability.
 * @return True when the catalogs were collected. The running game must still
 * verify its own capabilities.
 * @failure Leaves Document unchanged.
 */
bool Export(IAssetRegistry& Registry, const TArray<FString>& Roots, FJsonObject& Document, FString& OutError);

/** @brief Describes render types and bindings currently registered by the
 * host Editor.
 * @param Contract Receives shader, pipeline, binding and vertex factory
 * catalogs.
 * @pre Called on the game thread after module registration.
 * @validation Reads layout signatures only from initialized parameter
 * layouts.
 */
void CollectShaders(FJsonObject& Contract);
} // namespace Mod::ExportCodeGenerator::HostContent
