// Copyright (c) 2026 Nelaric Contributors
/** @file ClassExportSelection.h
 * @brief Resolves class markers across the translation units of one target.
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
/** @brief Owned declaration facts accumulated in binding order. No cursor
 * outlives its translation unit.
 */
class ClassExportSelection
{
public:
	/** @brief Associates a validated marker with its immediate class
	 * declaration.
	 * @param File Active source and its conditional spans.
	 * @param Records Class and struct declarations in this file, borrowed from
	 * the current unit.
	 * @param Marker Owned declaration metadata.
	 * @param Clang Clang API used to match the source marker to a declaration.
	 * @throws std::runtime_error On a misplaced marker or conflicting selectors
	 * for the same class.
	 */
	void Mark(ClangLibrary& Clang, const Source& File, const std::vector<CXCursor>& Records, ExportMacro Marker);

	/** @brief Reserves a method for its explicit marker, including disabled Hook
	 * stages.
	 * @param Clang Clang API for the active translation unit.
	 * @param File Source containing the explicit marker.
	 * @param Method Borrowed cursor for the marked method.
	 * @param Marker Access and export choices attached to the method.
	 * @return True if private API binding must wait for an explicit class
	 * grant.
	 * @throws std::runtime_error On incompatible markers or invalid private
	 * marker placement.
	 */
	bool Reserve(ClangLibrary& Clang, const Source& File, CXCursor Method, const ExportMacro& Marker);

	/** @brief Collects definition locations and expands known selections before
	 * the AST is released.
	 * @param Model Receives owned API records. Must be discarded on an analysis
	 * error.
	 * @param Facts Current live unit, borrowed only for this call.
	 * @param Module Owning module. Only definitions in its sources are
	 * eligible.
	 * @param Unit Original source of the command retained for late forward
	 * declarations.
	 * @param Arguments Target-specific compiler arguments used to recover a
	 * released definition.
	 * @param Options Validated target metadata choices.
	 * @param FullViews Receives explicit private API view requests only.
	 */
	void BindDefinitions(GenerationModel& Model, Traversal& Facts, const ModuleInput& Module, const fs::path& Unit,
	                     const std::vector<std::string>& Arguments, const MetadataOptions& Options,
	                     std::map<std::string, FullView>& FullViews);

	/** @brief Resolves markers encountered after their defining unit and
	 * completes private selection.
	 * @param Model Receives the remaining resolved declarations.
	 * @param Clang Clang API used to revisit deferred definitions.
	 * @param Options Target metadata settings used for export selection.
	 * @param FullViews Collects private view definitions requested by the
	 * class.
	 * @throws std::runtime_error At the source marker for missing definitions
	 * or ungranted private methods.
	 */
	void Finish(GenerationModel& Model, ClangLibrary& Clang, const MetadataOptions& Options,
	            std::map<std::string, FullView>& FullViews);

	/** @brief Returns whether an explicit callback owns this declaration, even
	 * if it publishes no stages.
	 * @param Usr Clang symbol identity of the candidate method.
	 * @return True if a callback marker has reserved the declaration.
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

	/** @brief Method metadata preserved until the owning class explicitly grants
	 * private access.
	 */
	struct PrivateMarker
	{
		/** @brief Validated method marker with its original permissions and
		 * compatibility names.
		 */
		ExportMacro Marker;
		/// Method name for a missing grant diagnostic.
		std::string Method;
		/// True for an adjacent UFUNCTION.
		bool bReflected;
		/// True after the method has been bound through a selected definition.
		bool bBound = false;
	};

	/** @brief Expands direct methods from a live definition using the common API
	 * binder.
	 * @param Model Receives the bound method descriptors.
	 * @param Clang Clang API for inspecting the live definition.
	 * @param Tu Translation unit that owns the record cursor.
	 * @param Record Definition of the class selected for export.
	 * @param Policy Access rules and expansion state for the selected class.
	 * @param Site Source location used to diagnose invalid declarations.
	 * @param Options Metadata settings of the owning target.
	 * @param FullViews Collects the private access views required by the
	 * methods.
	 * @throws std::runtime_error At the selected method if its signature or
	 * access cannot be represented.
	 */
	void Expand(GenerationModel& Model, ClangLibrary& Clang, CXTranslationUnit Tu, CXCursor Record, Selection& Policy,
	            const Definition& Site, const MetadataOptions& Options, std::map<std::string, FullView>& FullViews);

	/// Policy per canonical class USR, independent of declaration order.
	std::map<std::string, Selection> Selections;
	/// First owning definition per canonical class USR.
	std::map<std::string, Definition> Definitions;
	/** @brief Commands preserved for definitions seen before an unrelated
	 * forward declaration.
	 */
	std::map<fs::path, std::vector<std::string>> Commands;
	/** @brief Explicit API declarations supersede class expansion for that exact
	 * overload.
	 */
	std::set<std::string> ExplicitAPIs;
	/// Reserved Hook and Event USRs, including non-published stages.
	std::set<std::string> Callbacks;
	/// Private APIs require both explicit metadata and a matching class selection.
	std::map<std::string, PrivateMarker> PrivateAPIs;
};
} // namespace Mod::HeaderTool
