// Copyright (c) 2026 Nelaric Contributors
/** @file DeclarationBinding.h
 * @brief Connects source export markers to libclang declarations.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Ast/ClangLibrary.h"
#include "Analysis/Declarations/Ast/Source.h"
#include "Analysis/Declarations/Generation/APIExport.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"

#include <clang-c/Index.h>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace Mod::HeaderTool
{
/// Connects source export markers to libclang declarations.
class DeclarationBinding
{
public:
	/** @brief Resolves a method's signature into exported ABI value types.
	 * @param Model Generation model holding the target's type identities.
	 * @param Clang Library owning the current translation unit.
	 * @param Method Cursor of the selected C++ method.
	 * @param API Export under construction. Only class-selected private
	 * methods carry insertion sites for host access.
	 * @throws std::runtime_error On unsupported access or call projections.
	 */
	static void BindSignature(GenerationModel& Model, ClangLibrary& Clang, CXCursor Method, APIExport& API);
	/** @brief Binds a marker to the immediately following method.
	 * @param Model Generation model for resolving projected types.
	 * @param Clang Library owning the live method cursor.
	 * @param Macro Export options and source location of the marker.
	 * @param Source File used to validate placement and reflection metadata.
	 * @param Method Declaration following the marker in this translation unit.
	 * @return Owned source and type information for the bound export.
	 */
	static APIExport Bind(GenerationModel& Model, ClangLibrary& Clang, ExportMacro Macro, const Source& Source,
	                      CXCursor Method);

	/** @brief Resolves an API after marker placement and method selection.
	 * @param Model Owns the resolved type identities for this generation.
	 * @param Clang Library owning the live method cursor.
	 * @param Macro Validated API metadata, moved into the result.
	 * @param Method Direct member in the current translation unit.
	 * @param bReflected Whether the source declares a UFUNCTION.
	 * @param Access Host insertion sites for a class-selected private member.
	 * @param ClassScope Scope of an explicit API in the same class, if known.
	 * @return Owned export independent of the AST.
	 * @throws std::runtime_error At the declaration for invalid signatures.
	 */
	static APIExport BindMethod(GenerationModel& Model, ClangLibrary& Clang, ExportMacro Macro, CXCursor Method,
	                            bool bReflected, std::optional<PrivateMemberAccess> Access,
	                            std::string_view ClassScope);

	/** @brief Checks the gap for the declaration binding.
	 * @param Macro Macro supplied for the current operation.
	 * @param Source Source supplied for the current operation.
	 * @param DeclarationBegin Declaration begin supplied for the current
	 * operation.
	 * @return Whether the declaration binding accepted the requested operation.
	 */
	static bool CheckGap(const ExportMacro& Macro, const Source& Source, std::size_t DeclarationBegin);

private:
	/** @brief Handles field for the declaration binding.
	 * @param Macro Macro supplied for the current operation.
	 * @param Name Name supplied for the current operation.
	 * @return Text result for field.
	 */
	static std::string Field(const ExportMacro& Macro, std::string_view Name);
};
} // namespace Mod::HeaderTool
