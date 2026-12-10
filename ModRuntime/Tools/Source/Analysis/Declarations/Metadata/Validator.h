// Copyright (c) 2026 Nelaric Contributors
/** @file Validator.h
 * @brief Validates declarations against resolved metadata options.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Metadata/MetadataOptions.h"
#include "Analysis/Declarations/Metadata/MetadataValue.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"
#include "Analysis/Declarations/Scan/Lexer.h"

#include "ModExportMetadataSchema.h"

#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::HeaderTool
{
namespace Schema = Mod::ExportMetadata::Schema;

/// Applies the shared metadata schema and reports source-located errors.
class Validator
{
public:
	/** @brief Initializes a validator for declaration metadata validation.
	 * @param InMacro In macro supplied for the current operation.
	 * @param InOptions In options supplied for the current operation.
	 * @param Source Source supplied for the current operation.
	 */
	Validator(ExportMacro& InMacro, const MetadataOptions* InOptions, const std::string& Source);

	/** @brief Validates the validator for declaration metadata validation.
	 * @return The validate selected for declaration metadata validation.
	 */
	std::vector<std::string> Validate();
	/** @brief Reports whether the current value is version.
	 * @param Text Text supplied for the current operation.
	 * @return True when the version condition holds.
	 */
	static bool IsVersion(std::string_view Text);

private:
	/** @brief Reports whether the current value is type name.
	 * @param Text Text supplied for the current operation.
	 * @return True when the type name condition holds.
	 */
	static bool IsTypeName(std::string_view Text);

	/** @brief Handles error for the validator.
	 * @param Offset Offset supplied for the current operation.
	 * @param Reason Reason supplied for the current operation.
	 */
	void Error(std::size_t Offset, const std::string& Reason);

	/** @brief Resolves the hook policy for the validator.
	 * @param Names Names supplied for the current operation.
	 */
	void ResolveHookPolicy(const std::set<std::string>& Names);

	/** @brief Checks the choice for the validator.
	 * @param Spec Spec supplied for the current operation.
	 * @param Value Metadata value supplied to the validator.
	 */
	void CheckChoice(const Schema::FFieldSpec& Spec, const MetadataValue& Value);

	/** @brief Validates the value for the validator.
	 * @param Spec Spec supplied for the current operation.
	 * @param Value Metadata value supplied to the validator.
	 */
	void ValidateValue(const Schema::FFieldSpec& Spec, const MetadataValue& Value);

	/// Records the macro selected for the validator.
	ExportMacro& Macro;
	/// Address of the options accessed through the validator.
	const MetadataOptions* Options;
	/// Records the locations selected for the validator.
	Detail::Lexer Locations;
	/// Collection of diagnostics tracked by the validator.
	std::vector<std::string> Diagnostics;
};
} // namespace Mod::HeaderTool
