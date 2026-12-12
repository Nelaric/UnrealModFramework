// Copyright (c) 2026 Nelaric Contributors
#include "PluginSources.h"

#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "SDK/Packaging/BuildProgress.h"
#include "SDK/Packaging/StageFiles.h"
#include "SDK/Editor/DevelopmentEditorResources.h"
#include "SDK/Generation/BehaviorStages.h"
#include "SDK/Generation/CppLiteral.h"
#include "SDK/Generation/SDKPluginGenerator.h"
#include "SDK/Manifest/JsonDocument.h"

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
void WriteDevelopmentEditorResources(const fs::path& Source, bool bHasBehaviorCatalog, bool bStandalone)
{
	using namespace Mod::BuildTool;
	for (const EmbeddedResource& Resource : GetDevelopmentEditorResources())
	{
		const std::string_view Relative = Resource.RelativePath;
		if (Relative.starts_with("NativeSDK/"))
		{
			continue;
		}
		const std::string_view Contents{reinterpret_cast<const char*>(Resource.Bytes), Resource.Size};
		// A standalone editor has no game SDK to own a shared runtime module.
		// Compile its format code privately to preserve the single-module layout
		// and avoid colliding with a ModRuntime plugin in the same project.
		constexpr std::string_view FormatRoot = "Source/ModContentFormat/";
		if (bStandalone && Relative.starts_with(FormatRoot))
		{
			const auto SourceFile = Relative.substr(FormatRoot.size());
			if (SourceFile != "ModContentFormat.Build.cs" && SourceFile != "Private/ModContentFormatModule.cpp")
			{
				const auto Root = Source / "Source/DevelopmentEditor/Private/ModContentFormat";
				File::WriteFileAtomically(Path::ResolveGeneratedPath(Root, SourceFile), Contents);
			}
			continue;
		}
		const fs::path Destination = Path::ResolveGeneratedPath(Source, Resource.RelativePath);
		if (bHasBehaviorCatalog && Relative == "Source/DevelopmentEditor/DevelopmentEditor.Build.cs" &&
		    Contents.find("\"GameExport\"") == std::string_view::npos)
		{
			// The generated package collector uses the release's compiled parent
			// catalog. Only SDK-backed editor builds have this UE module.
			std::string Rules(Contents);
			const auto Dependencies = Rules.find("PrivateDependencyModuleNames.AddRange(");
			if (Dependencies == std::string::npos)
			{
				throw std::runtime_error("Cannot bind the author editor to the generated GameExport catalog.");
			}
			Rules.insert(Dependencies, "PrivateDependencyModuleNames.Add(\"GameExport\");\r\n\t\t"
			                           "PrivateDefinitions.Add(\"UMF_WITH_GAME_EXPORT=1\");\r\n\t\t");
			File::WriteFileAtomically(Destination, Rules);
			continue;
		}
		File::WriteFileAtomically(Destination, Contents);
	}
}

void WriteAuthorSettings(const SDKRequest& Request, const fs::path& Source)
{
	Json Data = {{"sdkVersion", Request.Document.at("sdkVersion")},
	             {"gameProject", Request.Document.at("game")},
	             {"contractHash", Request.Contract.at("contractHash")},
	             {"projectionHash", Request.Contract.at("projectionHash")},
	             {"nativeABIHash", Request.Contract.at("nativeABIHash")},
	             {"extensions", Json::array()},
	             {"types", Json::array()},
	             {"editorBehaviorAliases", EditorBehaviorAliases(Request.Contract)}};
	if (!Request.HostContentArtifact.is_null())
	{
		// Keep the potentially large reflection and shader catalogs out of
		// generated C++ while binding their exact bytes to this editor build.
		const Json& Content = Request.HostContentArtifact;
		Data["hostContentDigest"] = Content.at("hostContentDigest");
		Data["hostContentSha256"] = Content.at("contentHash");
		StageFiles::CopyFile(Mod::BuildTool::Path::PathFromUtf8(JsonDocument::Text(Content, "sourcePath")),
		                     Source / PluginSources::HostContentResource);
	}
	if (Request.HasWasmAuthoring())
	{
		Data["wasm"] = Request.Contract.at("wasm");
	}
	if (Request.Contract.contains("blueprintBehaviorVersion"))
	{
		Data["blueprintBehaviorVersion"] = Request.Contract.at("blueprintBehaviorVersion");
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
	std::string Header = "// Copyright (c) 2026 Nelaric Contributors\n#pragma once\n\n"
	                     "namespace Mod::Editor\n{\ninline constexpr const char* AuthorSettings[] = {\n";
	const std::string Bytes = Data.dump(-1, ' ', true);
	for (std::size_t Offset = 0; Offset < Bytes.size(); Offset += 2048)
	{
		Header += "\t" + CppLiteral::Literal(Bytes.substr(Offset, 2048)) + ",\n";
	}
	Header += "};\n} // namespace Mod::Editor\n";
	Mod::BuildTool::File::WriteFileAtomically(Source / "Source/DevelopmentEditor/Private/Packaging/ModSdkPackageData.h",
	                                          Header);
}

void AddDevelopmentModules(Json& Descriptor, bool bStandalone)
{
	auto& Modules = Descriptor.at("Modules");
	if (!bStandalone)
	{
		Modules.push_back(
		    {{"Name", PluginSources::ContentFormatModuleName}, {"Type", "Runtime"}, {"LoadingPhase", "Default"}});
	}
	Modules.push_back(
	    {{"Name", PluginSources::DevelopmentModuleName}, {"Type", "Editor"}, {"LoadingPhase", "Default"}});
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
		WriteDevelopmentEditorResources(Source, !Request.LifecycleArtifact.is_null(), false);
		WriteAuthorSettings(Request, Source);
		const auto DescriptorPath = Source / (JsonDocument::Text(Request.Document, "pluginName") + ".uplugin");
		auto Descriptor = JsonDocument::ReadJson(DescriptorPath);
		AddDevelopmentModules(Descriptor, false);
		Mod::BuildTool::File::WriteFileAtomically(DescriptorPath, Descriptor.dump(2) + '\n');
	}
}

fs::path PluginSources::PrepareDevelopmentSource(const fs::path& Source, const SDKRequest* Request)
{
	using namespace Mod::BuildTool;
	fs::create_directories(Path::FileSystemPath(Source.parent_path()));
	if (!fs::create_directory(Path::FileSystemPath(Source)))
	{
		throw std::runtime_error("Development editor source directory already exists: " + Path::PathToUtf8(Source));
	}
	const bool bHasCatalog = Request && !Request->LifecycleArtifact.is_null();
	WriteDevelopmentEditorResources(Source, bHasCatalog, Request == nullptr);
	if (Request)
	{
		WriteAuthorSettings(*Request, Source);
	}

	Json Descriptor = {{"FileVersion", 3},
	                   {"Version", 10},
	                   {"VersionName", "1.0.0-beta.0.dev.5"},
	                   {"FriendlyName", "模组开发 SDK 编辑器"},
	                   {"Description", "Independent mod development SDK editor for UnrealModFramework."},
	                   {"Category", "Mod Framework"},
	                   {"CanContainContent", false},
	                   {"IsBetaVersion", true},
	                   {"Installed", false},
	                   {"EnabledByDefault", false},
	                   {"Modules", Json::array()}};
	AddDevelopmentModules(Descriptor, Request == nullptr);
	if (bHasCatalog)
	{
		Descriptor["Plugins"] = Json::array({{{"Name", Request->Document.at("pluginName")}, {"Enabled", true}}});
	}
	const fs::path Plugin = Source / (std::string(DevelopmentPluginName) + ".uplugin");
	File::WriteFileAtomically(Plugin, Descriptor.dump(2) + "\n");
	return Plugin;
}
} // namespace Mod::SDKTool
