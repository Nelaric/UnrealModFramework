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

class EditorPackage
{
public:
	static fs::path FindUnrealBuildTool(const fs::path& AutomationTool);
	static EditorBuild DescribeBuild(const SDKRequest& Request);
	static void BuildDevelopmentPlugin(const EditorBuild& Editor, const fs::path& Work, const fs::path& Package);
	static void BuildPreparedDevelopmentPlugin(const EditorBuild& Editor, const fs::path& Work, const fs::path& Plugin);
	static void BuildPreparedSDKPlugin(const SDKRequest& Request, const EditorBuild& Editor, const fs::path& Work,
	                                   const fs::path& Plugin);

private:
	static void BuildPlugin(const EditorBuild& Editor, const fs::path& Plugin, const fs::path& Host,
	                        bool bEnableByDefault = false);
	static void VerifyEditorModule(const EditorBuild& Editor, const fs::path& Package, const std::string& Module);
};
} // namespace Mod::SDKTool
