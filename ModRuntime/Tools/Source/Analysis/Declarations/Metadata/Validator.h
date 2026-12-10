// Copyright (c) 2026 Nelaric Contributors
/** @file Validator.h */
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
	Validator(ExportMacro& InMacro, const MetadataOptions* InOptions, const std::string& Source);

	std::vector<std::string> Validate();
	static bool IsVersion(std::string_view Text);

private:
	static bool IsTypeName(std::string_view Text);

	void Error(std::size_t Offset, const std::string& Reason);

	void ResolveHookPolicy(const std::set<std::string>& Names);

	void CheckChoice(const Schema::FFieldSpec& Spec, const MetadataValue& Value);

	void ValidateValue(const Schema::FFieldSpec& Spec, const MetadataValue& Value);

	ExportMacro& Macro;
	const MetadataOptions* Options;
	Detail::Lexer Locations;
	std::vector<std::string> Diagnostics;
};
} // namespace Mod::HeaderTool
