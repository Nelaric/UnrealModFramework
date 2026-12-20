// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshNanite.h
 * @brief Exports Nanite clusters and hierarchy without GPU addresses or DDC
 * keys.
 */
#pragma once

#include "CoreMinimal.h"

class UStaticMesh;
class FStaticMeshRenderData;

namespace Nanite
{
struct FResources;
}

/// Editor collectors for Nanite resources and static mesh fallbacks.
namespace Mod::Editor::StaticMeshCompiler
{
/** @brief Collects a resident or editor-backed Nanite hierarchy.
 * @param Owner Mesh supplying any backed streaming pages.
 * @param Data Fully compiled Nanite hierarchy.
 * @param Ar Bounded slot archive receiving the presence flag and hierarchy.
 * @param Error Diagnostic on failure.
 * @return False for unresolved pages, invalid input or an unsupported
 * layout.
 */
bool GatherNaniteHierarchy(UObject& Owner, Nanite::FResources& Data, FArchive& Ar, FString& Error);

/** @brief Captures an optional hierarchy and checks the mesh fallback.
 * @param Mesh Original migrated asset.
 * @param Data Compiled mesh data.
 * @param Ar Portable slot stream.
 * @param Error Failure diagnostic.
 * @return True for an absent or fully represented hierarchy.
 */
bool GatherMeshNanite(UStaticMesh& Mesh, FStaticMeshRenderData& Data, FArchive& Ar, FString& Error);
} // namespace Mod::Editor::StaticMeshCompiler
