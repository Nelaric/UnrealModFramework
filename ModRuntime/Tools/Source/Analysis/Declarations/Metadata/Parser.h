// Copyright (c) 2026 Nelaric Contributors
/** @file Parser.h
 * @brief Parses the catalog syntax consumed by declaration analysis.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Metadata/MetadataField.h"
#include "Analysis/Declarations/Metadata/MetadataValue.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"
#include "Analysis/Declarations/Scan/Lexer.h"
#include "Analysis/Declarations/Scan/Token.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
using Detail::Token;

/// Parses marker arguments using the source buffer for precise locations.
class Parser
{
public:
	/** @brief Initializes a parser for declaration metadata validation.
	 * @param InMacro In macro supplied for the current operation.
	 * @param InSource In source supplied for the current operation.
	 */
	Parser(const ExportMacro& InMacro, const std::string& InSource);

	/** @brief Parses the parser for declaration metadata validation.
	 * @return The parse selected for declaration metadata validation.
	 */
	std::vector<MetadataField> Parse();

private:
	/** @brief Handles hex digit for the parser.
	 * @param Character Character supplied for the current operation.
	 * @return Hex digit value produced by the operation.
	 */
	static int HexDigit(char Character);

	/** @brief Reports whether the current value is punctuation.
	 * @param Token Token supplied for the current operation.
	 * @param Character Character supplied for the current operation.
	 * @return True when the punctuation condition holds.
	 */
	static bool IsPunctuation(const Token& Token, char Character);

	/** @brief Handles fail for the parser.
	 * @param Offset Offset supplied for the current operation.
	 * @param Reason Reason supplied for the current operation.
	 */
	[[noreturn]] void Fail(std::size_t Offset, const std::string& Reason) const;

	/** @brief Handles expect for the parser.
	 * @param Character Character supplied for the current operation.
	 */
	void Expect(char Character);

	/** @brief Returns the literal prefix associated with the parser.
	 * @param Token Token supplied for the current operation.
	 * @return Text result for literal prefix.
	 */
	std::string LiteralPrefix(const Token& Token) const;

	/** @brief Reports whether the current value is string.
	 * @param Token Token supplied for the current operation.
	 * @return True when the string condition holds.
	 */
	bool IsString(const Token& Token) const;

	/** @brief Appends the code point for the parser.
	 * @param Result Result record associated with the operation.
	 * @param Value Uint 32 t supplied to the parser.
	 * @param Offset Offset supplied for the current operation.
	 */
	void AppendCodePoint(std::string& Result, std::uint32_t Value, std::size_t Offset) const;

	/** @brief Decodes the string for the parser.
	 * @param Token Token supplied for the current operation.
	 * @return Text result for decode string.
	 */
	std::string DecodeString(const Token& Token) const;

	/** @brief Parses the scalar for the parser.
	 * @return Metadata value result for scalar.
	 */
	MetadataValue ParseScalar();

	/** @brief Parses the value for the parser.
	 * @return Metadata value result for value.
	 */
	MetadataValue ParseValue();

	/// Records the macro selected for the parser.
	const ExportMacro& Macro;
	/// Records the source selected for the parser.
	const std::string& Source;
	/// Records the lexer selected for the parser.
	Detail::Lexer Lexer;
};
} // namespace Mod::HeaderTool
