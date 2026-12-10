// Copyright (c) 2026 Nelaric Contributors
/** @file PortableNames.h */
#pragma once

#include <string>
#include <string_view>

namespace Mod::SDKTool
{
class PortableNames
{
public:
	static std::string Fold(std::string Value);
	/// Rejects identifiers that cannot be used in generated SDK C++.
	static void Identifier(std::string_view Value);
	/// Requires a relative public path with unambiguous components.
	static void PortablePath(std::string_view Value);
};
} // namespace Mod::SDKTool
