// Copyright (c) 2026 Nelaric Contributors
/** @file ModWorldCompiler.h
 * @brief Groups external map packages and compiles complete worlds.
 */
#pragma once

#include "ModPortableContent.h"

class UPackage;

/// Map processing for the author-side portable compiler.
namespace Mod::Editor
{
/** @brief Accounts for external objects with their owning source map.
 * @details External packages remain in L0. Their runtime exports live in
 * the owning world or in the generated cell that consumes the actor.
 */
class FWorldSources
{
public:
	/** @brief Resolves the owner of each map-specific external file.
	 * @param Files Sorted inventory of the saved migrated content.
	 * @param Error Receives the diagnostic on failure.
	 * @return False for an orphan, ambiguity or invalid external layout.
	 * @failure Discard the index on failure.
	 */
	bool Build(TConstArrayView<ModContent::FSourceFile> Files, FString& Error);

	/** @brief Reports whether a map owns the given source file.
	 * @param Path Relative path from the indexed inventory.
	 * @return True if compilation must occur within a map.
	 */
	bool IsExternal(const FString& Path) const;

	/** @brief Compiles the saved world and its streaming cells.
	 * @param Package Fully loaded map in its migrated namespace.
	 * @param Content Destination for the complete set of linked graphs.
	 * @param Deadline Absolute platform clock deadline in seconds.
	 * @param Error Receives a diagnostic on failure.
	 * @pre Run in an isolated author commandlet, on its game thread.
	 * @return True after accounting for every external package.
	 * @failure Discard the in-memory snapshots and the incomplete Mod.
	 */
	bool Compile(UPackage& Package, ModContent::FPortableContent& Content, double Deadline, FString& Error) const;

private:
	/// Map names relative to the plugin root and their ordered source files.
	TMap<FString, TArray<FString>> ExternalByMap;
	/// External file paths folded into their owner instead of emitted twice.
	TSet<FString> ExternalFiles;
};
} // namespace Mod::Editor
