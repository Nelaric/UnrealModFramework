// Copyright (c) 2026 Nelaric Contributors
/** @file CppSignature.h
 * @brief Formats C++ signatures used in generated source files.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/APIExport.h"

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
	static std::string ResultType(const APIExport& API);
	/** @brief Returns the parameters associated with the C++ signature.
	 * @param API API supplied for the current operation.
	 * @param bSource Whether to apply the source behavior.
	 * @param bOriginalNames Whether to apply the original names behavior.
	 * @return Text result for parameters.
	 */
	static std::string Parameters(const APIExport& API, bool bSource = false, bool bOriginalNames = false);
	/** @brief Returns the arguments associated with the C++ signature.
	 * @param API API supplied for the current operation.
	 * @param bSource Whether to apply the source behavior.
	 * @return Text result for arguments.
	 */
	static std::string Arguments(const APIExport& API, bool bSource = false);
	/** @brief Handles pointer type for the C++ signature.
	 * @param API API supplied for the current operation.
	 * @return Text result for pointer type.
	 */
	static std::string PointerType(const APIExport& API);
	/** @brief Renders the host member address expression for a bound C++ API.
	 * @param API Resolved declaration with either public access or approved
	 * copy insertion sites.
	 * @return Owned expression for static_cast to PointerType. Reflected
	 * Blueprint calls have no member address.
	 */
	static std::string MemberPointer(const APIExport& API);
	/** @brief Names the friend in the declaring class's enclosing namespace.
	 * @param API Private declaration selected by the class marker.
	 * @return Stable, unqualified accessor identifier shared by this class's
	 * selected overloads.
	 */
	static std::string AccessorName(const APIExport& API);
	/** @brief Emits one exact private member address inside its host-only
	 * friend.
	 * @param API Resolved private declaration. Compatible aliases share this
	 * implementation.
	 * @return Owned C++ definition preserving cv and noexcept qualifiers.
	 */
	static std::string AccessorMethod(const APIExport& API);
};
} // namespace Mod::HeaderTool
