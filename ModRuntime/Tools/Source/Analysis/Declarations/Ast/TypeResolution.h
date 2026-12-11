// Copyright (c) 2026 Nelaric Contributors
/** @file TypeResolution.h
 * @brief Resolves exported C++ types into the supported native model.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Ast/ClangLibrary.h"
#include "Analysis/Declarations/Ast/EngineHeader.h"
#include "Analysis/Declarations/Generation/API.h"
#include "Analysis/Declarations/Generation/APIType.h"
#include "Analysis/Declarations/Generation/GenerationInput.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"
#include "Analysis/Declarations/Generation/ModuleInput.h"
#include "Analysis/Declarations/Generation/ResolvedType.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"

#include <clang-c/Index.h>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Resolves exported C++ types into the supported native model.
class TypeResolution
{
public:
	/** @brief Resolves the owning module or returns null for external source
	 * files.
	 * @param Input Generation input supplied to the type resolution.
	 * @param File Filesystem path supplied as file for the type resolution.
	 * @return Module input result for owner module.
	 */
	static const ModuleInput* OwnerModule(const GenerationInput& Input, const fs::path& File);
	/** @brief Records the declaration and stable type identity in the shared
	 * model.
	 * @param Model Model supplied for the current operation.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Record Record supplied for the current operation.
	 * @param Macro Macro supplied for the current operation.
	 * @param ExportModule Export module supplied for the current operation.
	 * @param DeclaredScope Declared scope supplied for the current operation.
	 * @return Reference to the record.
	 */
	static ResolvedType& ResolveRecord(GenerationModel& Model, ClangLibrary& Clang, CXCursor Record,
	                                   const ExportMacro& Macro, const std::string& ExportModule = {},
	                                   std::string_view DeclaredScope = {});
	/** @brief Discovers the identity for the type resolution.
	 * @param Model Model supplied for the current operation.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Record Record supplied for the current operation.
	 * @param Macro Macro supplied for the current operation.
	 * @param File Filesystem path supplied as file for the type resolution.
	 * @param Module Module whose inputs or declarations are being processed.
	 * @param Scope Scope supplied for the current operation.
	 * @param bEngine Whether to apply the engine behavior.
	 * @return Type identity result for discover identity.
	 */
	static TypeIdentity DiscoverIdentity(GenerationModel& Model, ClangLibrary& Clang, CXCursor Record,
	                                     const ExportMacro& Macro, const fs::path& File, std::string_view Module,
	                                     std::string_view Scope, bool bEngine);
	/** @brief Handles infer export scope for the type resolution.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Record Record supplied for the current operation.
	 * @param Macro Macro supplied for the current operation.
	 * @return Text result for infer export scope.
	 */
	static std::string InferExportScope(ClangLibrary& Clang, CXCursor Record, const ExportMacro& Macro);
	/** @brief Resolves the type for libclang declaration analysis.
	 * @param Model Model supplied for the current operation.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Type Cx type supplied to the type resolution.
	 * @param API API supplied for the current operation.
	 * @param bInput Input supplied for libclang declaration analysis.
	 * @return API type result for type.
	 */
	static APIType ResolveType(GenerationModel& Model, ClangLibrary& Clang, CXType Type, const API& API, bool bInput);

private:
	/** @brief Reports whether the current value is object.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Record Record supplied for the current operation.
	 * @param Visited Visited supplied for the current operation.
	 * @param BaseName Base name supplied for the current operation.
	 * @return True when the object condition holds.
	 */
	static bool IsUObject(ClangLibrary& Clang, CXCursor Record, std::set<std::string>& Visited,
	                      std::string_view BaseName = "UObject");
	/** @brief Looks up the engine header used by the type resolution.
	 * @param Input Generation input supplied to the type resolution.
	 * @param File Filesystem path supplied as file for the type resolution.
	 * @return Engine header result for engine header.
	 */
	static EngineHeader FindEngineHeader(const GenerationInput& Input, const fs::path& File);
};
} // namespace Mod::HeaderTool
