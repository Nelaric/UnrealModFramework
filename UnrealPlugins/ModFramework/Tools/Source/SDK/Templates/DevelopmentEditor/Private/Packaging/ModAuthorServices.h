// Copyright (c) 2026 Nelaric Contributors
/** @file ModAuthorServices.h
 * @brief Collect language-independent service declarations before
 * compiling the Mod.
 */
#pragma once

#include "ModServiceContract.h"

namespace Mod::Editor
{
/** @brief Read compiled game metadata without loading host modules.
 * @param Error Receives a diagnostic on failure.
 * @param Out Receives the decoded game catalog on success.
 * @return True if the game published a valid operation catalog.
 */
bool ReadAuthorCatalog(Env::FGameCatalog& Out, FString& Error);

/** @brief One imported declaration. The provider can differ from the
 * original type's declaring Mod.
 */
struct FServiceImport
{
	/** @brief Canonical provider GUID, used only for packages that reference
	 * this service.
	 */
	FString Provider;
	/// Checked, normalized public schema.
	Env::FServiceDesc Contract;
};

/// One service offered by a concrete implementation in the current package.
struct FServiceExport
{
	/// Class identity assigned by the language adapter.
	FString ClassId;
	/** @brief Public schema. The transport never includes ClassId in an author
	 * exchange file.
	 */
	Env::FServiceDesc Contract;
};

/// Per-build service catalog shared by all language tools.
struct FAuthorServices
{
	/// GUID of the project being packaged.
	FString ModId;
	/// Interfaces that can be implemented without declaring a dependency on a Mod.
	TMap<FString, FServiceImport> GameInterfaces;
	/** @brief Look up an imported or game-authorized interface.
	 * @param Name Published interface or imported service name.
	 * @return The borrowed definition, or null for an unknown name.
	 */
	const FServiceImport* FindInterface(const FString& Name) const
	{
		const auto* Game = GameInterfaces.Find(Name);
		return Game ? Game : Imports.Find(Name);
	}
	/// Checked data-only declarations discovered under Services/.
	TMap<FString, FServiceImport> Imports;
	/// Explicitly exposed methods from the current project's language tools.
	TArray<FServiceExport> Exports;
	/** @brief Only references observed in source or compiled graph nodes become
	 * runtime dependencies.
	 */
	TSet<FString> Used;

	/** @brief Load and validate every service declaration in the current
	 * project.
	 * @param Error Receives the offending filename or contract.
	 * @return False on malformed declarations, conflicting owners or duplicate
	 * names.
	 */
	bool Discover(FString& Error);

	/** @brief Finalize a public interface, optionally implementing an existing
	 * definition.
	 * @param Item Class identity and locally extracted methods.
	 * @param Implements Imported service whose interface must be matched, or
	 * empty for a new interface.
	 * @param Error Receives a declaration diagnostic.
	 * @return True when the public binding has been recorded exactly once.
	 */
	bool Publish(FServiceExport Item, const FString& Implements, FString& Error);

	/** @brief Include existing object-backed offers in the exchange file.
	 * @param Extensions Validated game service bindings in the author project.
	 * @param Error Receives a diagnostic for conflicting service names.
	 * @return True when the published contracts have been collected.
	 */
	bool CollectObjectOffers(const FJsonObject& Extensions, FString& Error);

	/** @brief Export public declarations independently of compilation and
	 * dependency resolution.
	 * @param Filename Destination adjacent to the future .mod.
	 * @param Error Receives a write failure.
	 * @return True on success, including a project with no public services.
	 */
	bool WriteDeclarations(const FString& Filename, FString& Error) const;

	/** @brief Add only used imports and published implementations to the archive.
	 * @param Version Current Mod release.
	 * @param Extensions Optional existing host extension declarations.
	 * @param Error Receives a diagnostic on conflicts or missing imports.
	 * @return True when all service signatures have been frozen.
	 */
	bool Merge(const FString& Version, TSharedPtr<FJsonObject>& Extensions, FString& Error) const;
};

/** @brief Derive the C++ namespace of a published binding.
 * @param Name Original service name, including any dots or hyphens.
 * @return A portable namespace and header stem.
 */
FString NativeServiceName(const FString& Name);

/** @brief Emit field-wise native codecs without copying object layouts.
 * @param Types Checked value types in the provider or imported projection.
 * @param Prefix C++ namespace containing the generated record types.
 * @return Source text of codecs for the supplied declarations.
 */
FString ServiceCodecs(TConstArrayView<Env::FTypeDesc> Types, const FString& Prefix);

/** @brief Generate the native caller projection of the imported catalog.
 * @param Services Validated declarations.
 * @param Root Include root for this authoring job.
 * @param Error Receives a generator diagnostic.
 * @return True if every dependency could be emitted as a closed set of types.
 */
bool WriteServiceHeaders(const FAuthorServices& Services, const FString& Root, FString& Error);
} // namespace Mod::Editor
