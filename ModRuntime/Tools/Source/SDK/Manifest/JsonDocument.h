// Copyright (c) 2026 Nelaric Contributors
/** @file JsonDocument.h
 * @brief Loads JSON documents consumed by SDK validation.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <filesystem>
#include <initializer_list>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Loads JSON documents consumed by SDK validation.
class JsonDocument
{
public:
	/** @brief Reads bounded JSON with path-qualified diagnostics.
	 * @param Path Filesystem path supplied as path for the JSON document.
	 * @return JSON result for JSON.
	 */
	static Json ReadJson(const fs::path& Path);
	/** @brief Reads a required nonempty JSON string without control characters.
	 * @param Document Parsed JSON document containing the fields consumed by this
	 * operation.
	 * @param Key Key used to identify the entry within the current scope.
	 * @return Text result for text.
	 */
	static std::string Text(const Json& Document, const char* Key);
	/** @brief Requires a protocol format and supported schema version.
	 * @param Document Parsed JSON document containing the fields consumed by this
	 * operation.
	 * @param Format Format supplied for the current operation.
	 * @param Versions Versions supplied for the current operation.
	 */
	static void RequireFormat(const Json& Document, std::string_view Format, std::initializer_list<int> Versions = {1});
};
} // namespace Mod::SDKTool
