// Copyright (c) 2026 Nelaric Contributors
/** @file ContextDocument.h
 * @brief Reads and writes the host build context document.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include <filesystem>
#include <initializer_list>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Applies host-build JSON format, field and symbol requirements.
class ContextDocument
{
public:
	/** @brief Returns the text associated with the context document.
	 * @param Document Parsed JSON document containing the fields consumed by this
	 * operation.
	 * @param Key Key used to identify the entry within the current scope.
	 * @return Text result for text.
	 */
	static std::string Text(const Json& Document, std::string_view Key);
	/** @brief Reads the JSON used by the context document.
	 * @param Path Filesystem path supplied as path for the context document.
	 * @return JSON result for JSON.
	 */
	static Json ReadJson(const fs::path& Path);
	/** @brief Handles require format for the context document.
	 * @param Document Parsed JSON document containing the fields consumed by this
	 * operation.
	 * @param Format Format supplied for the current operation.
	 * @param Versions Versions supplied for the current operation.
	 */
	static void RequireFormat(const Json& Document, std::string_view Format, std::initializer_list<int> Versions = {1});
	/** @brief Handles require symbol for the context document.
	 * @param Symbol Symbol name used for lookup in the selected image or archive.
	 */
	static void RequireSymbol(std::string_view Symbol);
	/** @brief Handles require choice for the context document.
	 * @param Document Parsed JSON document containing the fields consumed by this
	 * operation.
	 * @param Key Key used to identify the entry within the current scope.
	 * @param Choices Choices supplied for the current operation.
	 */
	static void RequireChoice(const Json& Document, std::string_view Key,
	                          std::initializer_list<std::string_view> Choices);
};
} // namespace Mod::BuildTool
