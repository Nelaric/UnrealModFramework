// Copyright (c) 2026 Nelaric Contributors
#include "PluginSources.h"

#include "Common/Files/File.h"
#include "Common/Files/Path.h"
#include "ModSDKTool/src/Build/BuildProgress.h"
#include "ModSDKTool/src/Build/StageFiles.h"
#include "ModSDKTool/src/Editor/DevelopmentEditorResources.h"
#include "ModSDKTool/src/Generation/BehaviorStages.h"
#include "ModSDKTool/src/Generation/CppLiteral.h"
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
void WriteDevelopmentEditorResources(const fs::path& Source, bool bAuthor = false)
{
	using namespace Mod::BuildTool;
	for (const EmbeddedResource& Resource : GetDevelopmentEditorResources())
	{
		const std::string_view Relative = Resource.RelativePath;
		if (Relative.starts_with("NativeSDK/") ||
		    (bAuthor && (Relative.ends_with(".py") || Relative == "Resources/ModPackageTargets.inl" ||
		                 Relative.find("/ModSDKBuildEditor.") != Relative.npos)))
		{
			continue;
		}
		const fs::path Destination = Path::ResolveGeneratedPath(Source, Resource.RelativePath);
		const std::string_view Contents{reinterpret_cast<const char*>(Resource.Bytes), Resource.Size};
		File::WriteFileAtomically(Destination, Contents);
	}
}

void WriteAuthorSettings(const SDKRequest& Request, const fs::path& Source)
{
	Json Data = {{"sdkVersion", Request.Document.at("sdkVersion")},
	             {"gameProject", Request.Document.at("game")},
	             {"extensions", Json::array()},
	             {"types", Json::array()},
	             {"editorBehaviorAliases", EditorBehaviorAliases(Request.Contract)}};
	if (Request.Document.at("editor").value("platform", "") == "Mac")
	{
		const auto Engine = Request.AutomationTool.parent_path().parent_path().parent_path().parent_path();
		Data["macMinimum"] =
		    JsonDocument::Text(JsonDocument::ReadJson(Engine / "Config/Mac/Mac_SDK.json"), "DeploymentTarget");
	}
	for (const auto& Extension : Request.Contract.value("extensions", Json::array()))
	{
		Json Entry = {{"id", Extension.at("id")}, {"signatureHash", Extension.at("signatureHash")}};
		if (Extension.contains("nativeClass") && Extension.contains("nativeMember"))
		{
			Entry["class"] = Extension.at("nativeClass");
			Entry["methods"] = Json::array();
			for (const auto& [Method, Stage] : BehaviorStages(Extension))
			{
				Entry.at("methods").push_back(Method);
				if (Stage == "Event")
				{
					Entry["delegate"] = "Bind_" + Method;
				}
			}
		}
		Data.at("extensions").push_back(std::move(Entry));
	}
	for (const auto& Type : Request.Contract.value("types", Json::array()))
	{
		Json Entry = {{"id", Type.at("id")}};
		if (Type.contains("serviceSignature"))
		{
			Entry["serviceSignature"] = Type.at("serviceSignature");
		}
		if (Type.contains("nativeClass"))
		{
			Entry["class"] = Type.at("nativeClass");
			Entry["base"] = Type.value("nativeBaseClass", "UObject");
		}
		Data.at("types").push_back(std::move(Entry));
	}
	// Chunk literals individually to stay below MSVC's per-literal length limit.
	std::string Header = "// Copyright (c) 2026 Nelaric Contributors\n#pragma once\n\n#define UMF_AUTHOR_RELEASE 1\n"
	                     "\nnamespace Mod::Editor\n{\ninline constexpr const char* AuthorSettings[] = {\n";
	const std::string Bytes = Data.dump(-1, ' ', true);
	for (std::size_t Offset = 0; Offset < Bytes.size(); Offset += 2048)
	{
		Header += "\t" + CppLiteral::Literal(Bytes.substr(Offset, 2048)) + ",\n";
	}
	Header += "};\n} // namespace Mod::Editor\n";
	Mod::BuildTool::File::WriteFileAtomically(Source / "Source/DevelopmentEditor/Private/Packaging/ModSdkPackageData.h",
	                                          Header);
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
	if (!bGameHost && Request.Publication != SDKPublication::Versioned)
	{
		const bool bAuthor = Request.Publication == SDKPublication::AuthorRelease;
		WriteDevelopmentEditorResources(Source, bAuthor);
		if (bAuthor)
		{
			WriteAuthorSettings(Request, Source);
		}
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
