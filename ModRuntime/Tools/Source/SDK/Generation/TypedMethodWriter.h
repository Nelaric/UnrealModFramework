// Copyright (c) 2026 Nelaric Contributors
/** @file TypedMethodWriter.h */
#pragma once

#include <map>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>

namespace Mod::SDKTool
{
using Json = nlohmann::json;

class TypedMethodWriter
{
public:
	/// Renders a Blueprint-callable bridge to one resolved native API.
	static void WriteTypedMethod(std::ostringstream& Header, std::ostringstream& Source, const Json& API,
	                             const std::map<std::string, std::string>& Types, const std::string& Context,
	                             const std::string& Outcome, const std::string& LibraryClass,
	                             const std::string& APIMacro, const std::string& Plugin,
	                             const std::map<std::string, std::string>* ViewSignatures);

	static std::string NativeScalar(const std::string& Type);
};
} // namespace Mod::SDKTool
