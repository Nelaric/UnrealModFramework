// Copyright (c) 2026 Nelaric Contributors
/** @file API.h */
#pragma once

#include "Analysis/Declarations/Generation/APIParameter.h"
#include "Analysis/Declarations/Generation/APIType.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
/// The reflected argument name, property kind and invocation role.
struct BlueprintParameter
{
	std::string Name;
	std::string PropertyClass;
	std::string Role;
};

/// Resolved reflection metadata for invoking a Blueprint function.
struct BlueprintFunction
{
	std::vector<BlueprintParameter> Parameters;
	std::size_t Index = 0;
};

/// One exported member with stable identity, signature and permissions.
struct API
{
	ExportMacro Macro;
	std::string Module;
	std::string Owner;
	std::string DeclaringType;
	std::string Name;
	std::string ExportName;
	std::string NameLocation;
	std::string Id;
	std::string Version;
	std::string Scope;
	std::vector<std::string> Permissions;
	APIType Return;
	std::vector<APIParameter> Parameters;
	std::string SourceSignature;
	std::string DeclarationUsr;
	std::string Symbol;
	std::optional<BlueprintFunction> Blueprint;
	bool bConst = false;
	bool bNoexcept = false;
	bool bFullViewMember = false;
	bool bReflected = false;
};
} // namespace Mod::HeaderTool
