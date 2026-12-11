// Copyright (c) 2026 Nelaric Contributors
/** @file CppSignature.h
 * @brief Formats C++ signatures used in generated source files.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/API.h"

#include <string>

namespace Mod::HeaderTool
{
/// Renders signatures for generated code compiled in the UE host.
class CppSignature
{
public:
	/** @brief Handles result type for the C++ signature.
	 * @param API API supplied for the current operation.
	 * @return Text result for result type.
	 */
	static std::string ResultType(const API& API);
	/** @brief Returns the parameters associated with the C++ signature.
	 * @param API API supplied for the current operation.
	 * @param bSource Whether to apply the source behavior.
	 * @param bOriginalNames Whether to apply the original names behavior.
	 * @return Text result for parameters.
	 */
	static std::string Parameters(const API& API, bool bSource = false, bool bOriginalNames = false);
	/** @brief Returns the arguments associated with the C++ signature.
	 * @param API API supplied for the current operation.
	 * @param bSource Whether to apply the source behavior.
	 * @return Text result for arguments.
	 */
	static std::string Arguments(const API& API, bool bSource = false);
	/** @brief Handles pointer type for the C++ signature.
	 * @param API API supplied for the current operation.
	 * @return Text result for pointer type.
	 */
	static std::string PointerType(const API& API);
};
} // namespace Mod::HeaderTool
