// Copyright (c) 2026 Nelaric Contributors
/** @file NativeSignature.h
 * @brief Maps exported declarations to native ABI signatures.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/API.h"
#include "Analysis/Declarations/Generation/APIType.h"

#include <string>

namespace Mod::HeaderTool
{
/// Maps exported C++ signatures to the generated C ABI signatures.
class NativeSignature
{
public:
	/** @brief Handles scalar for the native signature.
	 * @param Type API type supplied to the native signature.
	 * @return Text result for scalar.
	 */
	static std::string Scalar(const APIType& Type);
	/** @brief Reports whether the current value is blueprint scalar.
	 * @param Type API type supplied to the native signature.
	 * @return True when the blueprint scalar condition holds.
	 */
	static bool IsBlueprintScalar(const APIType& Type);
	/** @brief Returns the parameters associated with the native signature.
	 * @param API API supplied for the current operation.
	 * @param bNames Whether to apply the names behavior.
	 * @return Text result for parameters.
	 */
	static std::string Parameters(const API& API, bool bNames);
	/** @brief Handles arguments for the native signature.
	 * @param API API supplied for the current operation.
	 * @param bSource Whether to apply the source behavior.
	 * @return Text result for arguments.
	 */
	static std::string Arguments(const API& API, bool bSource);
	/** @brief Handles member for the native signature.
	 * @param API API supplied for the current operation.
	 * @return Text result for member.
	 */
	static std::string Member(const API& API);
};
} // namespace Mod::HeaderTool
