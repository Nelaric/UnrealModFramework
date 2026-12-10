// Copyright (c) 2026 Nelaric Contributors
/** @file ResolvedType.h */
#pragma once

#include "Analysis/Declarations/Generation/TypeIdentity.h"

#include <cstddef>
#include <set>
#include <filesystem>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
/// A type declaration with resolved reflection and SDK exposure data.
struct ResolvedType
{
	TypeIdentity Identity;
	std::filesystem::path DeclarationFile;
	std::string ReflectedPath;
	std::string Module;
	std::string HeaderInclude;
	std::string BlueprintClass;
	std::vector<std::string> BlueprintSuperclasses;
	std::vector<std::size_t> APIs;
	std::set<std::string> MethodNames;
	std::string Symbol;
	std::string Signature;
	bool bLocalPlayerSubsystem = false;
	bool bWorldSubsystem = false;
	bool bFullView = false;
	bool bAllowWorldless = false;
};
} // namespace Mod::HeaderTool
