// Copyright (c) 2026 Nelaric Contributors
/** @file ClassExportSelection.h
 * @brief Resolves class markers across the translation units of one target.
 *
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Ast/FullView.h"
#include "Analysis/Declarations/Ast/Source.h"
#include "Analysis/Declarations/Ast/Traversal.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"
#include "Analysis/Declarations/Metadata/MetadataOptions.h"

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
/// Owns binding facts without retaining libclang cursors.
class ClassExportSelection
{
public:
	/** @brief Binds a class marker to the next class or struct declaration.
	 * @param Clang Library owning the active translation unit.
	 * @param File Active source with its conditional spans.
	 * @param Records Class and struct cursors borrowed from this unit.
	 * @param Marker Selection flags and location retained for diagnostics.
	 * @throws std::runtime_error On a misplaced marker, unnamed record,
	 * unstable declaration identity or conflicting access selectors.
	 */
	void Mark(ClangLibrary& Clang, const Source& File, const std::vector<CXCursor>& Records, ExportMacro Marker);

	/** @brief Reserves an overload for an explicit API, Hook or Event marker.
	 * @param Clang Library resolving the canonical declaration.
	 * @param File Source used to check adjacency and UFUNCTION placement.
	 * @param Method Live cursor of the explicitly marked method.
	 * @param Marker API options or callback metadata, including disabled
	 * stages.
	 * @return True if binding must wait for a class grant of private access.
	 * @throws std::runtime_error On unstable identity, incompatible markers
	 * or invalid private marker placement.
	 */
	bool Reserve(ClangLibrary& Clang, const Source& File, CXCursor Method, const ExportMacro& Marker);

	/** @brief Indexes definitions and expands selections before releasing the
	 * AST.
	 * @param Model Receives owned API records from selected definitions.
	 * @param Facts Traversal of the live unit, borrowed for this call.
	 * @param Module Owning module. Only its own definitions are eligible.
	 * @param Unit Source path of the command retained for late markers.
	 * @param Arguments Compiler arguments copied to reparse this unit.
	 * @param Options Validated metadata choices for this target.
	 * @param FullViews Collects view requests from explicit private APIs.
	 * @failure Discard the partially populated model on analysis errors.
	 */
	void BindDefinitions(GenerationModel& Model, Traversal& Facts, const ModuleInput& Module, const fs::path& Unit,
	                     const std::vector<std::string>& Arguments, const MetadataOptions& Options,
	                     std::map<std::string, FullView>& FullViews);

	/** @brief Resolves late class markers and outstanding private access grants.
	 * @param Model Receives API records from deferred selections.
	 * @param Clang Library used to reparse previously released units.
	 * @param Options Target metadata and export scope rules.
	 * @param FullViews Collects deferred private API view requests.
	 * @pre BindDefinitions has processed all units in the target.
	 * @throws std::runtime_error On missing or ambiguous definitions,
	 * failed reparsing or private methods without a matching grant.
	 */
	void Finish(GenerationModel& Model, ClangLibrary& Clang, const MetadataOptions& Options,
	            std::map<std::string, FullView>& FullViews);

	/** @brief Checks whether an explicit callback reserves an overload.
	 * @param Usr Canonical libclang identity of the method.
	 * @return True for a Hook or Event even when it publishes no stages.
	 */
	bool IsCallback(const std::string& Usr) const;

private:
	/// Normalized access policy for one canonical C++ record.
	struct Selection
	{
		/// First declaration for source diagnostics.
		ExportMacro Marker;
		/// Qualified name for definition diagnostics.
		std::string Name;
		/// Include directly declared public functions.
		bool bPublic;
		/// Include directly declared private functions.
		bool bPrivate;
		/// The owning module has supplied the full definition.
		bool bExpanded = false;
	};

	/// Stable lookup for a definition whose AST may already have been released.
	struct Definition
	{
		/// Source command that parsed this definition in its owning module.
		fs::path Unit;
		/// Physical header, including the module root.
		fs::path File;
		/// Byte position of the class name, used to recover the declaration cursor.
		unsigned Offset;
		/// Multiple physical definitions cannot be targeted by a single marker.
		bool bAmbiguous = false;
	};

	/// Method marker awaiting its class's private access grant.
	struct PrivateMarker
	{
		/// Original API options, permissions and compatibility names.
		ExportMacro Marker;
		/// Method name for a missing grant diagnostic.
		std::string Method;
		/// True for an adjacent UFUNCTION.
		bool bReflected;
		/// True after the method has been bound through a selected definition.
		bool bBound = false;
	};

	/** @brief Binds eligible methods declared directly by a selected class.
	 * @param Model Receives API records through the common method binder.
	 * @param Clang Library owning the live declaration cursors.
	 * @param Tu Translation unit containing the complete definition.
	 * @param Record Definition cursor in Tu.
	 * @param Policy Access selection marked expanded on success.
	 * @param Site Physical source path and byte offset of the definition.
	 * @param Options Export scope rules and metadata defaults.
	 * @param FullViews Collects view requests for marked private methods.
	 * @throws std::runtime_error If the selected method's scope, signature
	 * or access cannot be represented.
	 */
	void Expand(GenerationModel& Model, ClangLibrary& Clang, CXTranslationUnit Tu, CXCursor Record, Selection& Policy,
	            const Definition& Site, const MetadataOptions& Options, std::map<std::string, FullView>& FullViews);

	/// Policy per canonical class USR, independent of declaration order.
	std::map<std::string, Selection> Selections;
	/// First owning definition per canonical class USR.
	std::map<std::string, Definition> Definitions;
	/// Compile commands retained for late class markers.
	std::map<fs::path, std::vector<std::string>> Commands;
	/// Explicit APIs take precedence over automatic overload selection.
	std::set<std::string> ExplicitAPIs;
	/// Reserved Hook and Event USRs, including non-published stages.
	std::set<std::string> Callbacks;
	/// Private APIs require both explicit metadata and a matching class selection.
	std::map<std::string, PrivateMarker> PrivateAPIs;
};
} // namespace Mod::HeaderTool
