// Copyright (c) 2026 Nelaric Contributors
/** @file CppLiteral.h */
#pragma once

#include <string>

namespace Mod::SDKTool
{
class CppLiteral
{
public:
	inline static const std::string LineDoc = "///";
	/// Quotes a string for inclusion in a generated C++ source file.
	static std::string Literal(const std::string& Value);
};
} // namespace Mod::SDKTool
