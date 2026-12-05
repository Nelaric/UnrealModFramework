// Copyright (c) 2026 Nelaric Contributors
/** @file SdkRequest.h */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::SdkTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/**
* @note
* If you want to change the module name that Mod developers reference
* when creating Mods for your game, please make this change based on
* the source version of this plugin and recompile it.
*/
inline constexpr char RuntimeModuleName[] = "GameExport";


enum class SdkPublication
{
	Versioned,
	Current
};

/// Validated SDK inputs; source semantics belong to their export producers.
struct SdkRequest
{
	/// Project SDK settings file.
	fs::path File;
	/// SDK settings and resolved inputs used to describe the plan.
	Json Document;
	/// Frozen public contract and projection supplied by the generator.
	Json Contract;
	/// Canonical public contract file.
	fs::path ContractFile;
	/// Game project that owns the SDK settings and generated inputs.
	fs::path Project;
	/// Bundle directory owned by MDT.
	fs::path Output;
	SdkPublication Publication = SdkPublication::Versioned;
	bool bContractOnly = false;
	bool bDevelopment = false;
	/// Native MBT executable, never a shell command.
	fs::path Mbt;
	/// .NET host selected by the UE toolchain.
	fs::path Dotnet;
	/// Actual UE AutomationTool assembly.
	fs::path AutomationTool;
	/// Producer targets and immutable generation identities.
	Json Targets = Json::array();
	/// Generated standalone Client implementation compiled only in the shared UE module.
	Json ClientSource;
	/// Public include paths mapped to validated generated source files.
	Json Headers = Json::array();
	/// Optional hash-checked public connection descriptor supplied by MHT.
	Json ConnectionArtifact = nullptr;
	/// Optional declaration export used to generate the global Mod entry points.
	Json LifecycleArtifact = nullptr;
	/// Fingerprint of the frozen SDK input set.
	std::string Fingerprint;
	/// Input files protected from result writes and mid-build changes.
	Json Inputs = Json::array();
};
} // namespace Mod::SdkTool
