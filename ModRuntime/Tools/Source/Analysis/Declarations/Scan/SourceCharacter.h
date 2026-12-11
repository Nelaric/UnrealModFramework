// Copyright (c) 2026 Nelaric Contributors
/** @file SourceCharacter.h
 * @brief Tracks text locations while reading C++ source.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

namespace Mod::HeaderTool::Detail
{
/// Classifies bytes for the macro lexer, including UTF-8 identifier bytes.
class SourceCharacter
{
public:
	/** @brief Reports whether the current value is identifier start.
	 * @param Character Character supplied for the current operation.
	 * @return True when the identifier start condition holds.
	 */
	static bool IsIdentifierStart(char Character);
	/** @brief Reports whether the current value is digit.
	 * @param Character Character supplied for the current operation.
	 * @return True when the digit condition holds.
	 */
	static bool IsDigit(char Character);
	/** @brief Reports whether the current value is identifier continue.
	 * @param Character Character supplied for the current operation.
	 * @return True when the identifier continue condition holds.
	 */
	static bool IsIdentifierContinue(char Character);
	/** @brief Reports whether the current value is whitespace.
	 * @param Character Character supplied for the current operation.
	 * @return True when the whitespace condition holds.
	 */
	static bool IsWhitespace(char Character);
};
} // namespace Mod::HeaderTool::Detail
