// Copyright (c) 2026 Nelaric Contributors
/** @file GenerationFields.h
 * @brief Reads and validates required generation document fields.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Validates names and required fields from the UBT generation request.
class GenerationFields
{
public:
	/** @brief Handles required for the generation fields.
	 * @param Object Object supplied for the current operation.
	 * @param Key Key used to identify the entry within the current scope.
	 * @return Text result for required.
	 */
	static std::string Required(const Json& Object, const char* Key);
	/** @brief Handles require name for the generation fields.
	 * @param Text Text supplied for the current operation.
	 */
	static void RequireName(const std::string& Text);
	/** @brief Normalizes the text for the generation fields.
	 * @param Text Text supplied for the current operation.
	 * @return Text result for fold.
	 */
	static std::string Fold(std::string Text);
	/** @brief Resolves the root for the generation fields.
	 * @param Root Filesystem directory supplied as root for the generation
	 * fields.
	 * @param Text Text supplied for the current operation.
	 * @return Path to the resolve.
	 */
	static fs::path Resolve(const fs::path& Root, const std::string& Text);

private:
	/** @brief Handles identifier for the generation fields.
	 * @param Text Text supplied for the current operation.
	 * @return Whether the generation fields accepted the requested operation.
	 */
	static bool Identifier(std::string_view Text);
};
} // namespace Mod::HeaderTool
