// Copyright (c) 2026 Nelaric Contributors
/** @file SourceCharacter.h */
#pragma once

namespace Mod::HeaderTool::Detail
{
/// Classifies bytes for the macro lexer, including UTF-8 identifier bytes.
class SourceCharacter
{
public:
	static bool IsIdentifierStart(char Character);
	static bool IsDigit(char Character);
	static bool IsIdentifierContinue(char Character);
	static bool IsWhitespace(char Character);
};
} // namespace Mod::HeaderTool::Detail
