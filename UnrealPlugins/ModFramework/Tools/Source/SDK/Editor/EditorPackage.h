// Copyright (c) 2026 Nelaric Contributors
/** @file EditorPackage.h
 * @brief Packages the development plugin for an Editor SDK.
 * @details Part of ModTool's SDK generation and packaging.
 */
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
	/** @brief Finds the UBT assembly beside the resolved UE build tools.
	 * @param AutomationTool Automation tool supplied for the current operation.
	 * @return Path to the unreal build tool.
	 */
	static fs::path FindUnrealBuildTool(const fs::path& AutomationTool);
	/** @brief Resolves the authoring Editor target and process configuration.
	 * @param Request Inputs already selected for this operation.
	 * @return Editor build result for describe build.
	 */
	static EditorBuild DescribeBuild(const SDKRequest& Request);
	/** @brief Builds the development plugin used by the editor package.
	 * @param Editor Editor supplied for the current operation.
	 * @param Work Work supplied for the current operation.
	 * @param Package Package supplied for the current operation.
	 */
	static void BuildDevelopmentPlugin(const EditorBuild& Editor, const fs::path& Work, const fs::path& Package);
	/** @brief Builds the embedded DevelopmentEditor staged for the SDK.
	 * @param bPortable Whether the SDK includes the portable compiler.
	 * @param GamePlugin Borrowed GameExport descriptor when the editor is
	 * paired with a game. Empty for standalone tools. Staging or UBT failure
	 * aborts publication.
	 * @param Editor Editor supplied for the current operation.
	 * @param Work Work supplied for the current operation.
	 * @param Plugin Plugin supplied for the current operation.
	 */
	static void BuildPreparedDevelopmentPlugin(const EditorBuild& Editor, const fs::path& Work, const fs::path& Plugin,
	                                           const fs::path& GamePlugin, bool bPortable);
	/** @brief Builds the generated SDK module for the authoring Editor target.
	 * @param Request Inputs already selected for this operation.
	 * @param Editor Editor supplied for the current operation.
	 * @param Work Work supplied for the current operation.
	 * @param Plugin Plugin supplied for the current operation.
	 */
	static void BuildPreparedSDKPlugin(const SDKRequest& Request, const EditorBuild& Editor, const fs::path& Work,
	                                   const fs::path& Plugin);

private:
	/** @brief Builds the plugin used by the editor package.
	 * @param Editor Editor supplied for the current operation.
	 * @param Plugin Plugin supplied for the current operation.
	 * @param Host Host supplied for the current operation.
	 * @param bEnableByDefault Whether to apply the enable by default behavior.
	 */
	static void BuildPlugin(const EditorBuild& Editor, const fs::path& Plugin, const fs::path& Host,
	                        bool bEnableByDefault = false);
	/** @brief Verifies the editor module for the editor package.
	 * @param Editor Editor supplied for the current operation.
	 * @param Package Package supplied for the current operation.
	 * @param Module Module whose inputs or declarations are being processed.
	 */
	static void VerifyEditorModule(const EditorBuild& Editor, const fs::path& Package, const std::string& Module);
};
} // namespace Mod::SDKTool
