// Copyright (c) 2026 Nelaric Contributors
#include "AuthorToolchains.h"

#include "SDK/Packaging/BuildProgress.h"
#include "SDK/Packaging/StageFiles.h"
#include "Toolchain/AuthorToolchains.h"

namespace Mod::SDKTool
{
void StageAuthorToolchains(const SDKRequest& Request, const fs::path& Plugin)
{
	const auto Engine = Request.AutomationTool.parent_path().parent_path().parent_path().parent_path();
	const auto Toolchains = Platform::DiscoverAuthorToolchains(
	    {Engine, Request.Dotnet, Request.AutomationTool, Request.Project.parent_path()},
	    [](std::string_view Message) { BuildProgress::ReportStage("PrepareNativeTools", std::string(Message)); });
	for (const auto& Toolchain : Toolchains)
	{
		StageFiles::CopyTree(Toolchain.Root, Plugin / "Resources/Toolchains" / Toolchain.Name, ".py");
	}
}
} // namespace Mod::SDKTool
