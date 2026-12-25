// Copyright (c) 2026 Nelaric Contributors
#include "PluginSources.h"

#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "SDK/Packaging/BuildProgress.h"
#include "SDK/Packaging/StageFiles.h"
#include "SDK/Editor/DevelopmentEditorResources.h"
#include "SDK/Generation/BehaviorStages.h"
#include "SDK/Generation/NativeSDKWriter.h"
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
void WriteDevelopmentEditorResources(const fs::path& Source, bool bHasBehaviorCatalog, bool bPortable)
{
	using namespace Mod::BuildTool;
	for (const EmbeddedResource& Resource : GetDevelopmentEditorResources())
	{
		const std::string_view Relative = Resource.RelativePath;
		if (Relative.starts_with("NativeSDK/"))
		{
			continue;
		}
		// Service graph nodes require the lifecycle's generated ModEnv module.
		if (!bHasBehaviorCatalog &&
		    (Relative.starts_with("Content/Localization/ModEnv") || Relative.ends_with("/ModServiceNode.h") ||
		     Relative.ends_with("/ModServiceNode.cpp") || Relative.ends_with("/ModServiceDetails.cpp")))
		{
			continue;
		}
		const std::string_view Contents{reinterpret_cast<const char*>(Resource.Bytes), Resource.Size};
		// Only a game with a verified content contract can ship the
		// portable compiler. The author project never supplies this flag.
		if (!bPortable && (Relative.starts_with("Source/ModContent/") ||
		                   Relative.starts_with("Source/DevelopmentEditor/Private/Packaging/ModContentCompiler/")))
		{
			continue;
		}
		const fs::path Destination = Path::ResolveGeneratedPath(Source, Resource.RelativePath);
		if (Relative == "Source/DevelopmentEditor/DevelopmentEditor.Build.cs")
		{
			std::string Rules(Contents);
			const auto Dependencies = Rules.find("PrivateDependencyModuleNames.AddRange(");
			if (Dependencies == std::string::npos)
			{
				throw std::runtime_error("Cannot bind the author editor to its SDK modules.");
			}
			std::string Bindings = bPortable ? "PrivateDefinitions.Add(\"UMF_WITH_PORTABLE_CONTENT=1\");\r\n\t\t"
			                                 : "PrivateDefinitions.Add(\"UMF_WITH_PORTABLE_CONTENT=0\");\r\n\t\t";
			if (bPortable)
			{
				Bindings += "PrivateDependencyModuleNames.AddRange(new[] { \"ModContent\", \"AudioExtensions\", "
				            "\"AudioPlatformConfiguration\", \"ImageCore\", \"NavigationSystem\", \"PhysicsCore\", "
				            "\"RenderCore\", \"RHI\", \"TextureCompressor\" });\r\n\t\t";
			}
			if (bHasBehaviorCatalog)
			{
				Bindings += "PrivateDependencyModuleNames.AddRange(new[] { \"GameExport\", \"ModEnv\" });\r\n\t\t"
				            "PrivateDefinitions.Add(\"UMF_WITH_GAME_EXPORT=1\");\r\n\t\t";
			}
			Rules.insert(Dependencies, Bindings);
			File::WriteFileAtomically(Destination, Rules);
			continue;
		}
		File::WriteFileAtomically(Destination, Contents);
	}
}

void WriteAuthorSettings(const SDKRequest& Request, const fs::path& Source)
{
	using namespace Mod::BuildTool;
	std::string Includes = "// Copyright (c) 2026 Nelaric Contributors\n#pragma once\n";
	std::string Constructors;
	for (const auto& FileEntry : Request.AuthorFiles)
	{
		StageFiles::CopyFile(Path::PathFromUtf8(JsonDocument::Text(FileEntry, "sourcePath")),
		                     Path::ResolveGeneratedPath(Source, JsonDocument::Text(FileEntry, "relativePath")));
	}
	for (const auto& [Id, Entry] : Request.Authoring.items())
	{
		const auto Key = JsonDocument::Text(Entry, "key");
		Includes += "#include \"Adapters/" + Key + "/Adapter.h\"\n";
		Constructors += "\tRegister(TEXT(" + CppLiteral::Literal(Id) + "), TEXT(\"Resources/Authoring/" + Key +
		                "\"), MakeUnique<" + JsonDocument::Text(Entry, "adapter") + ">());\n";
	}
	File::WriteFileAtomically(Source / "Source/DevelopmentEditor/Private/Packaging/ModAuthoringRegistry.inl",
	                          Includes + "\nnamespace Mod::Editor\n{\nvoid FModAuthoring::Load()\n{\n" + Constructors +
	                              "}\n}\n");
	Json Data = {{"sdkCallVersion", 1},
	             {"catalog", Request.Contract.at("catalog")},
	             {"sdkVersion", Request.Document.at("sdkVersion")},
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
		StageFiles::CopyFile(Path::PathFromUtf8(JsonDocument::Text(Content, "sourcePath")),
		                     Source / PluginSources::HostContentResource);
	}
	WriteNativeSettings(Request, Data);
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

void AddDevelopmentModules(Json& Descriptor, bool bPortable, bool bHasBehaviorCatalog)
{
	auto& Targets = Descriptor["LocalizationTargets"];
	Targets.push_back({{"Name", "ModDevelopmentEditor"}, {"LoadingPolicy", "Editor"}});
	if (bHasBehaviorCatalog)
	{
		Targets.push_back({{"Name", "ModEnvEditor"}, {"LoadingPolicy", "Editor"}});
		Targets.push_back({{"Name", "ModEnvPropertyNames"}, {"LoadingPolicy", "PropertyNames"}});
		Targets.push_back({{"Name", "ModEnvToolTips"}, {"LoadingPolicy", "ToolTips"}});
	}

	auto& Modules = Descriptor.at("Modules");
	if (bPortable)
	{
		Modules.push_back(
		    {{"Name", PluginSources::ContentModuleName}, {"Type", "Runtime"}, {"LoadingPhase", "Default"}});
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
		const bool bPortable = !Request.HostContentArtifact.is_null();
		const bool bHasCatalog = !Request.LifecycleArtifact.is_null();
		WriteDevelopmentEditorResources(Source, bHasCatalog, bPortable);
		WriteAuthorSettings(Request, Source);
		const auto DescriptorPath = Source / (JsonDocument::Text(Request.Document, "pluginName") + ".uplugin");
		auto Descriptor = JsonDocument::ReadJson(DescriptorPath);
		AddDevelopmentModules(Descriptor, bPortable, bHasCatalog);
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
	const bool bPortable = Request && !Request->HostContentArtifact.is_null();
	WriteDevelopmentEditorResources(Source, bHasCatalog, bPortable);
	if (Request)
	{
		WriteAuthorSettings(*Request, Source);
	}

	Json Descriptor = {{"FileVersion", 3},
	                   {"Version", 13},
	                   {"VersionName", "1.0.0-beta.3.0"},
	                   {"FriendlyName", "Mod Development SDK Editor"},
	                   {"Description", "Independent mod development SDK editor for UnrealModFramework."},
	                   {"Category", "Mod Framework"},
	                   {"CanContainContent", false},
	                   {"IsBetaVersion", true},
	                   {"Installed", false},
	                   {"EnabledByDefault", false},
	                   {"Modules", Json::array()}};
	AddDevelopmentModules(Descriptor, bPortable, bHasCatalog);
	if (bHasCatalog)
	{
		Descriptor["Plugins"] = Json::array({{{"Name", Request->Document.at("pluginName")}, {"Enabled", true}}});
	}
	const fs::path Plugin = Source / (std::string(DevelopmentPluginName) + ".uplugin");
	File::WriteFileAtomically(Plugin, Descriptor.dump(2) + "\n");
	return Plugin;
}
} // namespace Mod::SDKTool
