// Copyright (c) 2026 Nelaric Contributors
/** @file ReferenceWriter.h */
#pragma once

#include <sstream>
#include <string>

namespace Mod::SDKTool
{
class ReferenceWriter
{
public:
	/// Renders the typed reference and resolution methods of a behavior.
	static void WriteReference(std::ostringstream& Header, const std::string& Name, const std::string& SecondName,
	                           const std::string& APIMacro);
};
} // namespace Mod::SDKTool
