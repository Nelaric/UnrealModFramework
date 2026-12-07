// Copyright (c) 2026 Nelaric Contributors
#include "PluginSources.h"

#include "Common/Files/File.h"
#include "Common/Files/Path.h"
#include "ModSDKTool/src/Build/BuildProgress.h"
#include "ModSDKTool/src/Build/StageFiles.h"
#include "ModSDKTool/src/Editor/DevelopmentEditorResources.h"
#include "ModSDKTool/src/Generation/SDKPluginGenerator.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <string_view>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace
{
void WriteDevelopmentEditorResources(const fs::path& Source)
{
	using namespace Mod::BuildTool;
	for (const EmbeddedResource& Resource : GetDevelopmentEditorResources())
	{
		if (Resource.RelativePath.starts_with("NativeSDK/"))
		{
			continue;
		}
		const fs::path Destination = Path::ResolveGeneratedPath(Source, Resource.RelativePath);
		const std::string_view Contents{reinterpret_cast<const char*>(Resource.Bytes), Resource.Size};
		File::WriteFileAtomically(Destination, Contents);
	}
}

Json DevelopmentEditorModule()
{
	return {{"Name", PluginSources::DevelopmentModuleName}, {"Type", "Editor"}, {"LoadingPhase", "Default"}};
}
} // namespace

void PluginSources::PrepareSDKSource(const SDKRequest& Request, const fs::path& Source, bool bGameHost)
{
	BuildProgress::ReportStage("GenerateSdk", "Generating SDK source from the verified export contract.");
	SDKPluginGenerator::GenerateSDKPlugin(Request, Source, bGameHost);
	const auto Client = Mod::BuildTool::Path::PathFromUtf8(JsonDocument::Text(Request.ClientSource, "sourcePath"));
	StageFiles::CopyFile(Client, Source / "Source" / RuntimeModuleName / "Private" / Client.filename());
	if (!bGameHost && Request.Publication == SDKPublication::Current)
	{
		WriteDevelopmentEditorResources(Source);
		const auto DescriptorPath = Source / (JsonDocument::Text(Request.Document, "pluginName") + ".uplugin");
		auto Descriptor = JsonDocument::ReadJson(DescriptorPath);
		Descriptor.at("Modules").push_back(DevelopmentEditorModule());
		Mod::BuildTool::File::WriteFileAtomically(DescriptorPath, Descriptor.dump(2) + '\n');
	}
}

fs::path PluginSources::PrepareDevelopmentSource(const fs::path& Source)
{
	using namespace Mod::BuildTool;
	fs::create_directories(Path::FileSystemPath(Source.parent_path()));
	if (!fs::create_directory(Path::FileSystemPath(Source)))
	{
		throw std::runtime_error("Development editor source directory already exists: " + Path::PathToUtf8(Source));
	}
	WriteDevelopmentEditorResources(Source);

	const Json Descriptor = {{"FileVersion", 3},
	                         {"Version", 9},
	                         {"VersionName", "1.0.0-beta.0.dev.4"},
	                         {"FriendlyName", "模组开发 SDK 编辑器"},
	                         {"Description", "Independent mod development SDK editor for UnrealModFramework."},
	                         {"Category", "Mod Framework"},
	                         {"CanContainContent", false},
	                         {"IsBetaVersion", true},
	                         {"Installed", false},
	                         {"EnabledByDefault", false},
	                         {"Modules", Json::array({DevelopmentEditorModule()})}};
	const fs::path Plugin = Source / (std::string(DevelopmentPluginName) + ".uplugin");
	File::WriteFileAtomically(Plugin, Descriptor.dump(2) + "\n");
	return Plugin;
}
} // namespace Mod::SDKTool
