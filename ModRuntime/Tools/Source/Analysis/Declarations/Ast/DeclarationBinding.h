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
#include <string>
#include <string_view>

namespace Mod::HeaderTool
{
/// Connects source export markers to libclang declarations.
class DeclarationBinding
{
public:
	/** @brief Resolves the method signature into the exported ABI value types.
	 * @param Model Model supplied for the current operation.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Method Method supplied for the current operation.
	 * @param API API supplied for the current operation.
	 */
	static void BindSignature(GenerationModel& Model, ClangLibrary& Clang, CXCursor Method, APIExport& API);
	/** @brief Binds a marker to its following declaration and resolves export
	 * fields.
	 * @param Model Model supplied for the current operation.
	 * @param Clang Loaded libclang interface for the current analysis.
	 * @param Macro Macro supplied for the current operation.
	 * @param Source Source supplied for the current operation.
	 * @param Method Method supplied for the current operation.
	 * @return Source and type information for the bound export.
	 */
	static APIExport Bind(GenerationModel& Model, ClangLibrary& Clang, ExportMacro Macro, const Source& Source,
	                      CXCursor Method);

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
