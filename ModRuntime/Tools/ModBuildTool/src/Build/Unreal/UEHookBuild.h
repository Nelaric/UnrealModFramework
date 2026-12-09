// Copyright (c) 2026 Nelaric Contributors
/** @file UEHookBuild.h */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

struct UEHookTarget
{
	fs::path Engine;
	fs::path Project;
	std::string Target;
	std::string Platform;
	std::string Configuration;
	std::string Architecture;
	std::string Mode;
	fs::path Metadata;
	std::string SourceCommit;
	std::string EngineCommit;
	bool bLocalMetadata = false;
};

class UEHookBuild
{
public:
	/// Builds one UBT target using the current MHT-generated Hook sources.
	static void Run(const UEHookTarget& Target);
	/// Reports whether the target's UBT graph includes ModRuntime.
	static bool UsesModRuntime(const UEHookTarget& Target);
	/// Builds a target without the ModRuntime host pipeline.
	static void BuildWithoutExports(const UEHookTarget& Target);
	/// Updates one Editor's native reflection in place after the Editor exits.
	static void RefreshEditor(const UEHookTarget& Target);
	/// Runs UHT and MHT without compiling or linking the host target.
	static void GenerateContract(const UEHookTarget& Target, const fs::path& Root);
	static fs::path MetadataInputs(const UEHookTarget& Target);
	/// Supplies replacement compile inputs to an already running UBT build.
	static void RewriteNativeCompileActions(const fs::path& Actions);
	static void ExportGameActions(const UEHookTarget& Target, const fs::path& Actions, bool bPrepare);
	static void ExecuteGameActions(const UEHookTarget& Target, const fs::path& Actions);
	/// Verifies the compiled image owning a Runtime module against the target receipt.
	static nlohmann::json VerifyGameRuntime(const UEHookTarget& Target, const std::string& Module);
};
} // namespace Mod::BuildTool
