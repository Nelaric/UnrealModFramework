// Copyright (c) 2026 Nelaric Contributors
/** @file GeneratedSource.h
 * @brief Represents an emitted source file before publication.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <string>

namespace Mod::HeaderTool
{
/// Centralizes quoting, source encoding and prologues for C++ output.
class GeneratedSource
{
public:
	/** @brief Handles quote for the generated source.
	 * @param Text Text supplied for the current operation.
	 * @return Text result for quote.
	 */
	static std::string Quote(const std::string& Text);
	/** @brief Handles wide for the generated source.
	 * @param Text Text supplied for the current operation.
	 * @return Text result for wide.
	 */
	static std::string Wide(const std::string& Text);
	/** @brief Handles prologue for the generated source.
	 * @param File Location used for the file.
	 * @return Text result for prologue.
	 */
	static std::string Prologue(const std::string& File);
	/** @brief Handles forward for the generated source.
	 * @param Name Name supplied for the current operation.
	 * @return Text result for forward.
	 */
	static std::string Forward(const std::string& Name);
	/** @brief Handles API macro for the generated source.
	 * @param Module Module whose inputs or declarations are being processed.
	 * @return Text result for API macro.
	 */
	static std::string APIMacro(std::string Module);
	/** @brief Returns the source bytes associated with the generated source.
	 * @param Text Text supplied for the current operation.
	 * @return Text result for source bytes.
	 */
	static std::string SourceBytes(std::string Text);
};
} // namespace Mod::HeaderTool
