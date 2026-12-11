// Copyright (c) 2026 Nelaric Contributors
/** @file Token.h
 * @brief Represents a token read by the export marker lexer.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <cstddef>
#include <string>

namespace Mod::HeaderTool::Detail
{
/// A lexical token with its half-open range in the source bytes.
struct Token
{
	/// Values used to distinguish kind in the lexical export scan.
	enum class EKind
	{
		/// No input tokens remain.
		End,
		/// A name token used in a declaration or metadata field.
		Identifier,
		/// A literal value read from source text.
		Literal,
		/// A punctuation character used by the scanner.
		Punctuation,
	};

	/// Records the kind selected for the token.
	EKind Kind = EKind::End;
	/// Text reported to the consumer of the token.
	std::string Text;
	/// Records the punctuation selected for the token.
	char Punctuation = '\0';
	/// Records the begin selected for the token.
	std::size_t Begin = 0;
	/// Records the end selected for the token.
	std::size_t End = 0;
};
} // namespace Mod::HeaderTool::Detail
