// Copyright (c) 2026 Nelaric Contributors
/** @file EditorPackage.h */
#pragma once

#include "SDK/Packaging/SDKRequest.h"
#include "SDK/Editor/EditorBuild.h"

#include <filesystem>
#include <string>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

/// Builds and verifies SDK Editor plugins with the resolved Unreal tools.
class EditorPackage
{
public:
	/// Finds the UBT assembly beside the resolved UE build tools.
	static fs::path FindUnrealBuildTool(const fs::path& AutomationTool);
	/// Resolves the authoring Editor target and process configuration.
	static EditorBuild DescribeBuild(const SDKRequest& Request);
	static void BuildDevelopmentPlugin(const EditorBuild& Editor, const fs::path& Work, const fs::path& Package);
	/// Builds the embedded DevelopmentEditor staged for the SDK.
	static void BuildPreparedDevelopmentPlugin(const EditorBuild& Editor, const fs::path& Work, const fs::path& Plugin);
	/// Builds the generated SDK module for the authoring Editor target.
	static void BuildPreparedSDKPlugin(const SDKRequest& Request, const EditorBuild& Editor, const fs::path& Work,
	                                   const fs::path& Plugin);

private:
	static void BuildPlugin(const EditorBuild& Editor, const fs::path& Plugin, const fs::path& Host,
	                        bool bEnableByDefault = false);
	static void VerifyEditorModule(const EditorBuild& Editor, const fs::path& Package, const std::string& Module);
};
} // namespace Mod::SDKTool
