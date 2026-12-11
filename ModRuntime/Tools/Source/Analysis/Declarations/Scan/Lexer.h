// Copyright (c) 2026 Nelaric Contributors
/** @file Lexer.h
 * @brief Tokenizes source text for declaration marker scanning.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Scan/EditorBranches.h"
#include "Analysis/Declarations/Scan/Token.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Mod::HeaderTool::Detail
{
namespace fs = std::filesystem;

/// Tokenizes marker source while preserving physical byte positions.
class Lexer
{
public:
	/** @brief Borrows the source buffer for the duration of lexical scanning.
	 * @param InPath Location used for the in.
	 * @param InSource In source supplied for the current operation.
	 * @param StartOffset Start offset supplied for the current operation.
	 * @param bInIgnoreDirectives Whether to apply the in ignore directives
	 * behavior.
	 */
	Lexer(const fs::path& InPath, const std::string& InSource, std::size_t StartOffset = 0,
	      bool bInIgnoreDirectives = true);
	/** @brief Reads the lexer used by the lexical export scan.
	 * @return Token result for read.
	 */
	Token Read();
	/** @brief Handles peek for the lexer.
	 * @return Token result for peek.
	 */
	Token Peek();
	/** @brief Reports whether the current value is editor only.
	 * @return True when the editor only condition holds.
	 */
	bool IsEditorOnly() const;
	/** @brief Handles location for the lexer.
	 * @param Offset Offset supplied for the current operation.
	 * @return Pair result for location.
	 */
	std::pair<std::size_t, std::size_t> Location(std::size_t Offset) const;
	/** @brief Handles fail for the lexer.
	 * @param Offset Offset supplied for the current operation.
	 * @param Message Text reported to the caller or diagnostic consumer.
	 */
	[[noreturn]] void Fail(std::size_t Offset, const std::string& Message) const;

private:
	/** @brief Skips the splices for the lexer.
	 * @param Offset Offset supplied for the current operation.
	 * @return Skip splices value produced by the operation.
	 */
	std::size_t SkipSplices(std::size_t Offset) const;
	/** @brief Handles character for the lexer.
	 * @param Distance Distance supplied for the current operation.
	 * @return Text result for character.
	 */
	char Character(std::size_t Distance = 0) const;
	/// Handles advance for the lexer.
	void Advance();
	/** @brief Handles matches for the lexer.
	 * @param First First supplied for the current operation.
	 * @param Second Second supplied for the current operation.
	 * @return Whether the lexer accepted the requested operation.
	 */
	bool Matches(char First, char Second) const;
	/// Skips the line comment for the lexer.
	void SkipLineComment();
	/// Skips the block comment for the lexer.
	void SkipBlockComment();
	/// Skips the directive for the lexer.
	void SkipDirective();
	/// Skips the trivia for the lexer.
	void SkipTrivia();
	/** @brief Reads the identifier used by the lexer.
	 * @return Text result for identifier.
	 */
	std::string ReadIdentifier();
	/** @brief Reads the quoted literal used by the lexer.
	 * @param Begin Begin supplied for the current operation.
	 */
	void ReadQuotedLiteral(std::size_t Begin);
	/** @brief Reads the raw literal used by the lexer.
	 * @param Begin Begin supplied for the current operation.
	 */
	void ReadRawLiteral(std::size_t Begin);
	/// Reads the number used by the lexer.
	void ReadNumber();
	/** @brief Reads the token used by the lexer.
	 * @return Token result for token.
	 */
	Token ReadToken();

	/// Filesystem location for path used by the lexer.
	const fs::path& Path;
	/// Records the source selected for the lexer.
	const std::string& Source;
	/// Position of the position in the associated input.
	std::size_t Position = 0;
	/// Flag consulted when handling at line start in the lexer.
	bool bAtLineStart = true;
	/// Flag consulted when handling ignore directives in the lexer.
	bool bIgnoreDirectives = true;
	/// Records the branches selected for the lexer.
	EditorBranches Branches;
	/// Collection of line starts tracked by the lexer.
	std::vector<std::size_t> LineStarts;
	/// Records the lookahead selected for the lexer.
	std::optional<Token> Lookahead;
};
} // namespace Mod::HeaderTool::Detail
