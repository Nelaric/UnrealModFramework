// Copyright (c) 2026 Nelaric Contributors
#include "MetadataBundle.h"

#include "Host/Files/BuildLock.h"
#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "Common/Files/ProjectDescriptor.h"
#include "Host/Files/TemporaryName.h"
#include "Common/Hash/Hash.h"
#include "Host/Process/ProcessEnvironment.h"
#include "Target/GameTarget.h"
#include "Unreal/UnrealHost.h"
#include "HostBuild/ArchiveBuild/ContextDocument.h"
#include "HostBuild/ArchiveBuild/OwnedStage.h"
#include "HostBuild/Unreal/UEHookBuild.h"
#include "HostBuild/Unreal/UEInvocation.h"

#include "ModExportMetadataSchema.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace Mod::BuildTool
{
namespace
{
constexpr const char* Format = "UMF.MetadataBundle";
constexpr const char* Generator = "ModBuildTool.Metadata/3";
constexpr const char* Payloads[] = {"options.json", "blueprints.json", "inputs.json"};
namespace Schema = ExportMetadata::Schema;

struct Roots
{
	fs::path Project;
	fs::path Engine;
	std::map<std::string, fs::path, std::less<>> PluginRoots;

	Roots(fs::path Project, fs::path Engine) : Project(std::move(Project)), Engine(std::move(Engine))
	{
		for (const auto& Descriptor : Tools::ProjectDescriptor::FindPlugins(this->Project))
		{
			const auto Name = Path::PathToUtf8(Descriptor.stem());
			const auto Root = Descriptor.parent_path();
			if (!PluginRoots.emplace(Name, Root).second)
			{
				throw std::runtime_error("Ambiguous plugin identity for Metadata inputs: " + Name);
			}
		}
	}

	std::string Encode(const fs::path& Path) const
	{
		std::error_code Error;
		const fs::path Native = BuildTool::Path::FileSystemPath(Path);
		fs::path File = fs::weakly_canonical(Native, Error);
		if (Error)
		{
			// Optional inputs may be absent or unreadable; keep their lexical identity.
			File = Native.lexically_normal();
		}
		for (const auto& [Name, Root] : {std::pair{"Project/", Project.parent_path()}, std::pair{"Engine/", Engine}})
		{
			auto Relative = File.lexically_relative(Root);
			if (!Relative.empty() && Relative != "." && *Relative.begin() != "..")
			{
				return Name + BuildTool::Path::PathToUtf8(Relative);
			}
		}
		for (const auto& [Name, Root] : PluginRoots)
		{
			const auto Relative = File.lexically_relative(Root);
			if (!Relative.empty() && Relative != "." && *Relative.begin() != "..")
			{
				return "Plugin/" + Name + "/" + Path::PathToUtf8(Relative);
			}
		}
		throw std::runtime_error("Metadata input is outside the Project and Engine roots: " +
		                         BuildTool::Path::PathToUtf8(Path));
	}

	fs::path Resolve(std::string_view Logical) const
	{
		if (Logical.find_first_of("\\:") != std::string_view::npos)
		{
			throw std::runtime_error("Metadata paths must use portable, root-relative names.");
		}
		if (Logical.starts_with("Project/"))
		{
			return Path::ResolveGeneratedPath(Project.parent_path(), Logical.substr(8));
		}
		if (Logical.starts_with("Engine/"))
		{
			return Path::ResolveGeneratedPath(Engine, Logical.substr(7));
		}
		if (Logical.starts_with("Plugin/"))
		{
			const auto End = Logical.find('/', 7);
			if (const auto Plugin = PluginRoots.find(Logical.substr(7, End - 7));
			    End != Logical.npos && Plugin != PluginRoots.end())
			{
				return Path::ResolveGeneratedPath(Plugin->second, Logical.substr(End + 1));
			}
		}
		throw std::runtime_error("Unknown metadata input root: " + std::string(Logical));
	}
};

Json Identity(const UEHookTarget& Target)
{
	return {{"name", Target.Target},
	        {"platform", Target.Platform},
	        {"architecture", Target.Architecture},
	        {"configuration", Target.Configuration}};
}

void RequireCommits(const UEHookTarget& Target)
{
	if (Target.bLocalMetadata)
	{
		return;
	}
	for (const auto* Commit : {&Target.SourceCommit, &Target.EngineCommit})
	{
		if (Commit->size() != 40 || Commit->find_first_not_of("0123456789abcdef") != std::string::npos)
		{
			throw std::runtime_error("Metadata requires full lowercase source and engine commit IDs.");
		}
	}
}

Json EngineIdentity(const UEHookTarget& Target, const Roots& Files)
{
	const auto Version = ContextDocument::ReadJson(Files.Engine / "Build/Build.version");
	Json Identity = {{"major", Version.at("MajorVersion")},
	                 {"minor", Version.at("MinorVersion")},
	                 {"patch", Version.at("PatchVersion")}};
	if (Target.bLocalMetadata)
	{
		Identity["buildVersionSha256"] = Hash::HashFile(Files.Engine / "Build/Build.version");
		Identity["ubtSha256"] = Hash::HashFile(Files.Engine / "Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll");
	}
	else
	{
		Identity["upstreamCommit"] = Target.EngineCommit;
	}
	return Identity;
}

std::string Lower(std::string Value)
{
	std::ranges::transform(Value, Value.begin(),
	                       [](unsigned char Character) { return static_cast<char>(std::tolower(Character)); });
	return Value;
}

bool IsUserConfig(const fs::path& File)
{
	const auto Name = Lower(Path::PathToUtf8(File.filename()));
	return Name.ends_with(".ini") && (Name.starts_with("user") || Name == "defaulteditorperprojectusersettings.ini");
}

std::string Trim(std::string Value)
{
	const auto First = Value.find_first_not_of(" \t\r");
	const auto Last = Value.find_last_not_of(" \t\r");
	return First == Value.npos ? "" : Value.substr(First, Last - First + 1);
}

std::string NormalizedText(const fs::path& FilePath)
{
	std::string Input = File::ReadFile(FilePath);
	std::string Text;
	Text.reserve(Input.size());
	for (std::size_t I = Input.starts_with("\xef\xbb\xbf") ? 3 : 0; I < Input.size(); ++I)
	{
		if (Input[I] != '\r' || I + 1 == Input.size() || Input[I + 1] != '\n')
		{
			Text.push_back(Input[I]);
		}
	}
	return Text;
}

void Walk(const fs::path& Root, const auto& Visit, bool bIncludeContent = false)
{
	if (!fs::is_directory(Path::FileSystemPath(Root)))
	{
		return;
	}
	for (auto It = fs::recursive_directory_iterator(Path::FileSystemPath(Root));
	     It != fs::recursive_directory_iterator(); ++It)
	{
		if (It->is_directory())
		{
			const auto Name = Lower(Path::PathToUtf8(It->path().filename()));
			if (Name == "binaries" || Name == "intermediate" || Name == "saved" || Name == "obj" || Name == "bin" ||
			    Name == "tools" || (!bIncludeContent && Name == "content"))
			{
				It.disable_recursion_pending();
			}
		}
		else if (It->is_regular_file())
		{
			Visit(It->path());
		}
	}
}

/// Caches input digests by file identity so repeated metadata passes read only changed files.
class InputHashCache
{
public:
	explicit InputHashCache(fs::path Location) : Store(std::move(Location))
	{
		try
		{
			if (!fs::is_regular_file(Path::FileSystemPath(Store)))
			{
				return;
			}
			const Json Document = Json::parse(File::ReadFile(Store));
			if (Document.at("format").get<std::string>() != CacheFormat || Document.at("schemaVersion").get<int>() != 0)
			{
				return;
			}
			for (const auto& [Key, Value] : Document.at("entries").items())
			{
				Entries.emplace(Key, Entry{Value.at("size").get<std::int64_t>(), Value.at("mtime").get<std::int64_t>(),
				                           Value.at("hash").get<std::string>()});
			}
			// Entries must predate the cache file, so an edit inside the same
			// timestamp tick as the previous save still forces a rehash.
			const auto Margin =
			    std::chrono::duration_cast<fs::file_time_type::duration>(std::chrono::seconds(2)).count();
			TrustedBefore = fs::last_write_time(Path::FileSystemPath(Store)).time_since_epoch().count() - Margin;
		}
		catch (const std::exception&)
		{
			Entries.clear();
			TrustedBefore = 0;
		}
	}

	/// Returns the digest of exact file bytes, reusing an unchanged entry.
	std::string HashFile(std::string_view Logical, const fs::path& Input)
	{
		return Lookup(Logical, Input, "file", [&] { return Hash::HashFile(Input); });
	}

	/// Returns the digest of normalized text, reusing an unchanged entry.
	std::string HashText(std::string_view Logical, const fs::path& Input)
	{
		return Lookup(Logical, Input, "text", [&] { return Hash::HashBytes(NormalizedText(Input)); });
	}

	/// Writes changed entries for the next process.
	void Save()
	{
		if (!bDirty)
		{
			return;
		}
		Json Document = {{"format", CacheFormat}, {"schemaVersion", 0}, {"entries", Json::object()}};
		for (const auto& [Key, Value] : Entries)
		{
			Document["entries"][Key] = {{"size", Value.Size}, {"mtime", Value.Mtime}, {"hash", Value.Hash}};
		}
		fs::create_directories(Path::FileSystemPath(Store.parent_path()));
		File::WriteFileAtomically(Store, Document.dump() + '\n');
		bDirty = false;
	}

private:
	struct Entry
	{
		std::int64_t Size = 0;
		std::int64_t Mtime = 0;
		std::string Hash;
	};

	static constexpr const char* CacheFormat = "UMF.MetadataInputHashCache";

	template <typename Compute>
	std::string Lookup(std::string_view Logical, const fs::path& Input, std::string_view Kind, Compute&& ComputeHash)
	{
		const auto File = Path::FileSystemPath(Input);
		std::error_code Error;
		const auto Bytes = fs::file_size(File, Error);
		if (Error)
		{
			return ComputeHash();
		}
		const auto Size = static_cast<std::int64_t>(Bytes);
		const auto Mtime = fs::last_write_time(File).time_since_epoch().count();
		const auto Key = std::string(Kind) + ':' + std::string(Logical);
		if (const auto It = Entries.find(Key);
		    It != Entries.end() && It->second.Size == Size && It->second.Mtime == Mtime && Mtime < TrustedBefore)
		{
			return It->second.Hash;
		}
		const auto Digest = ComputeHash();
		Entries.insert_or_assign(Key, Entry{Size, static_cast<std::int64_t>(Mtime), Digest});
		bDirty = true;
		return Digest;
	}

	fs::path Store;
	std::map<std::string, Entry, std::less<>> Entries;
	std::int64_t TrustedBefore = 0;
	bool bDirty = false;
};

std::map<std::string, InputHashCache, std::less<>>& InputHashCaches()
{
	static std::map<std::string, InputHashCache, std::less<>> Caches;
	return Caches;
}

InputHashCache& CacheFor(const Roots& Files)
{
	const auto Key = Path::PathToUtf8(Files.Project);
	if (const auto It = InputHashCaches().find(Key); It != InputHashCaches().end())
	{
		return It->second;
	}
	return InputHashCaches()
	    .emplace(Key, InputHashCache(Files.Project.parent_path() / "Intermediate/ModTools/MetadataInputHashCache.json"))
	    .first->second;
}

void SaveInputHashCaches()
{
	for (auto& Cached : InputHashCaches())
	{
		Cached.second.Save();
	}
}

Json SourceInputs(const Roots& Files)
{
	Json Result = Json::object();
	const auto Record = [&](const fs::path& Input)
	{
		const auto Logical = Files.Encode(Input);
		Result[Logical] = CacheFor(Files).HashText(Logical, Input);
	};
	Record(Files.Project);
	const auto RecordSource = [&](const fs::path& Input)
	{
		if (IsUserConfig(Input))
		{
			return;
		}
		const auto Extension = Lower(Path::PathToUtf8(Input.extension()));
		if (Extension == ".ini" || Extension == ".json" || Extension == ".uplugin" || Extension == ".cs" ||
		    Extension == ".csproj" || Extension == ".h" || Extension == ".hpp" || Extension == ".inl" ||
		    Extension == ".c" || Extension == ".cpp" || Extension == ".cc" || Extension == ".mm")
		{
			Record(Input);
		}
	};
	for (const auto* Directory : {"Source", "Config", "Plugins", "Platforms"})
	{
		Walk(Files.Project.parent_path() / Directory, RecordSource);
	}
	for (const auto& [Name, Root] : Files.PluginRoots)
	{
		Walk(Root, RecordSource);
	}
	return Result;
}

Json AssetInventory(const Roots& Files)
{
	Json Result = Json::object();
	const auto RecordAsset = [&](const fs::path& Asset)
	{
		const auto Extension = Lower(Path::PathToUtf8(Asset.extension()));
		if (Extension == ".uasset" || Extension == ".umap")
		{
			const auto Logical = Files.Encode(Asset);
			Result[Logical] = CacheFor(Files).HashFile(Logical, Asset);
		}
	};
	for (const auto* Directory : {"Content", "Plugins"})
	{
		Walk(Files.Project.parent_path() / Directory, RecordAsset, true);
	}
	for (const auto& [Name, Root] : Files.PluginRoots)
	{
		Walk(Root / "Content", RecordAsset, true);
	}
	return Result;
}

struct ProjectedConfig
{
	std::string Text;
	bool bAffectsExportOptions = false;
};

ProjectedConfig ConfigProjection(const fs::path& Input)
{
	std::istringstream Ini(NormalizedText(Input));
	std::string Section, Line;
	ProjectedConfig Projection;
	while (std::getline(Ini, Line))
	{
		Line = Trim(std::move(Line));
		if (Line.starts_with('[') && Line.ends_with(']'))
		{
			Section = Lower(Trim(Line.substr(1, Line.size() - 2)));
		}
		const auto Equals = Line.find('=');
		if (Equals == Line.npos || Line.starts_with(';') || Line.starts_with('#'))
		{
			continue;
		}
		const auto Key = Lower(Trim(Line.substr(0, Equals)));
		if (Section == "modexportmetadata" || Section == "coreredirects")
		{
			const auto NameStart = std::min(Key.find_first_not_of("~+.-!@*^"), Key.size());
			const auto Name = std::string_view(Key).substr(NameStart);
			Projection.bAffectsExportOptions |= Section == "modexportmetadata" || Name == "functionredirects";
			Projection.Text += Section + ":" + Key + "=" + Trim(Line.substr(Equals + 1)) + "\n";
		}
	}
	return Projection;
}

std::string_view IniPlatform(std::string_view Platform)
{
	if (Platform == "Win64")
	{
		return "Windows";
	}
	if (Platform == "LinuxArm64")
	{
		return "Linux";
	}
	return Platform;
}

bool RelevantPlatform(const fs::path& Input, std::string_view Platform)
{
	const auto Family = Lower(std::string(IniPlatform(Platform)));
	const std::set<std::string_view> Platforms{"windows", "mac", "linux", "linuxarm64",
	                                           "android", "ios", "tvos",  "visionos"};
	for (const auto& Part : Input)
	{
		const auto Name = Lower(Path::PathToUtf8(Part));
		if (Platforms.contains(Name) && Name != Family && (Name != "linuxarm64" || Family != "linux"))
		{
			return false;
		}
	}
	return true;
}

Json ConfigInputs(const Roots& Files, const Json& ConfigRoots, std::string_view Platform, bool bCrossArchitecture)
{
	std::set<std::string> Search = ConfigRoots.get<std::set<std::string>>();
	const std::string Family(IniPlatform(Platform));
	for (const auto* Root : {"Project/", "Engine/"})
	{
		Search.insert(std::string(Root) + "Config");
		Search.insert(std::string(Root) + "Platforms/" + Family + "/Config");
		if (std::string_view(Family) == "Linux")
		{
			Search.insert(std::string(Root) + "Platforms/LinuxArm64/Config");
		}
	}
	Json Result = Json::object();
	for (const auto& Directory : Search)
	{
		Walk(Files.Resolve(Directory),
		     [&](const fs::path& Input)
		     {
			     if (Lower(Path::PathToUtf8(Input.extension())) != ".ini")
			     {
				     return;
			     }
			     const auto Logical = Files.Encode(Input);
			     if (!RelevantPlatform(Path::PathFromUtf8(Logical), Platform))
			     {
				     return;
			     }
			     const auto Projection = ConfigProjection(Input);
			     if (Projection.Text.empty())
			     {
				     return;
			     }
			     const auto Key = Lower(Logical);
			     const bool bEditorConfig = Key == "editor.ini" || Key.ends_with("/editor.ini") ||
			                                Key.ends_with("/defaulteditor.ini") || Key.starts_with("editor/") ||
			                                Key.find("/editor/") != Key.npos;
			     // Keep engine editor plugin asset redirects in the fingerprint for Blueprint loading.
			     const bool bEngineEditorAssetRedirects =
			         Key.starts_with("engine/plugins/editor/") && !Projection.bAffectsExportOptions;
			     if (IsUserConfig(Input) || Key.find("/custom/") != Key.npos ||
			         (bEditorConfig && !bEngineEditorAssetRedirects) ||
			         (bCrossArchitecture && (Key.find("arm64") != Key.npos || Key.find("x64") != Key.npos)))
			     {
				     throw std::runtime_error("Target-specific configuration cannot share these metadata semantics: " +
				                              Logical);
			     }
			     Result[Logical] = Hash::HashBytes(Projection.Text);
		     });
	}
	return Result;
}

Json DiscoverTargetTypes(const Roots& Files, const fs::path& Output, bool bIncludeNonDefault)
{
	const auto Environment = ProcessEnvironment::CaptureEnvironment();
	const auto UBT = Files.Engine / "Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll";
	std::vector<std::string> Arguments{Path::PathToUtf8(UBT),
	                                   "-Mode=QueryTargets",
	                                   "-Project=" + Path::PathToUtf8(Files.Project),
	                                   "-DontIncludeParentAssembly",
	                                   "-NoEngineChanges",
	                                   "-WaitMutex",
	                                   "-Output=" + Path::PathToUtf8(Output)};
	if (bIncludeNonDefault)
	{
		Arguments.emplace_back("-IncludeAllTargets");
	}
	UEInvocation::Run(UEInvocation::Dotnet(Files.Engine, Environment), Arguments, Files.Project.parent_path(),
	                  Environment, "query project targets");
	const auto Document = ContextDocument::ReadJson(Output);
	Json Types = Json::object();
	for (const auto& Target : Document.at("Targets"))
	{
		const auto Name = ContextDocument::Text(Target, "Name");
		if (Name.empty() ||
		    Name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != Name.npos ||
		    Types.contains(Name))
		{
			throw std::runtime_error("UBT returned an invalid or duplicate project target: " + Name);
		}
		Types[Name] = ContextDocument::Text(Target, "Type");
	}
	return Types;
}

Json AllowedTargets(const Json& Types, const UEHookTarget& Producer)
{
	const bool bNative = Tools::GameTarget::IsDesktopTarget(Producer.Platform, Producer.Architecture);
	if (!Types.is_object() || Types.value(Producer.Target, "") != "Editor" || !bNative ||
	    (Producer.Configuration != "Development" &&
	     (!Producer.bLocalMetadata || (Producer.Configuration != "Debug" && Producer.Configuration != "DebugGame"))))
	{
		throw std::runtime_error("Metadata requires a supported native project Editor target.");
	}
	Json Targets = Json::array({Identity(Producer)});
	if (Producer.bLocalMetadata)
	{
		for (const auto* Configuration : {"Development", "Debug", "DebugGame"})
		{
			if (Producer.Configuration != Configuration)
			{
				auto Editor = Producer;
				Editor.Configuration = Configuration;
				Targets.push_back(Identity(Editor));
			}
		}
	}
	for (const auto& [Name, Type] : Types.items())
	{
		if (Type != "Game" && Type != "Client" && Type != "Server")
		{
			continue;
		}
		const auto Add = [&](std::string_view Platform, std::string_view Architecture)
		{
			auto Consumer = Producer;
			Consumer.Target = Name;
			Consumer.Platform = Platform;
			Consumer.Architecture = Architecture;
			Consumer.Configuration = "Development";
			Targets.push_back(Identity(Consumer));
			if (Producer.bLocalMetadata)
			{
				for (const auto* Configuration : {"Debug", "DebugGame", "Test", "Shipping"})
				{
					Consumer.Configuration = Configuration;
					Targets.push_back(Identity(Consumer));
				}
			}
			else if (Tools::GameTarget::IsMobile(Platform))
			{
				Consumer.Configuration = "Shipping";
				Targets.push_back(Identity(Consumer));
			}
		};
		Add(Producer.Platform, Producer.Architecture);
		// These are eligible consumers of the export snapshot. Only the machine
		// compiling a particular Game needs its target SDK and toolchain.
		if (Type == "Game" || Type == "Client")
		{
			Add("IOS", "arm64");
			Add("Android", "arm64");
		}
		if (Producer.bLocalMetadata && Producer.Platform == "Win64")
		{
			Add("Linux", "x64");
		}
		if (Producer.bLocalMetadata && Producer.Platform == "Mac")
		{
			Add("Mac", Producer.Architecture == "arm64" ? "x64" : "arm64");
		}
	}
	return Targets;
}

void ValidateBlueprints(const Json& Blueprints)
{
	if (Blueprints.at("format") != "UMF.BlueprintExports" || Blueprints.at("schemaVersion") != 0 ||
	    !Blueprints.at("types").is_array() || !Blueprints.at("inputs").is_array())
	{
		throw std::runtime_error("Invalid Blueprint export snapshot.");
	}
	std::set<std::string> TypeIds;
	std::set<std::string> Classes;
	for (const auto& Type : Blueprints.at("types"))
	{
		if (!TypeIds.insert(Lower(ContextDocument::Text(Type, "typeId"))).second ||
		    !Classes.insert(ContextDocument::Text(Type, "class")).second)
		{
			throw std::runtime_error("Duplicate Blueprint export identity.");
		}
		for (const auto& Extension : Type.at("extensions"))
		{
			if (Extension.contains("structLayout") ||
			    (Extension.contains("structPath") && Extension.value("structShape", "").empty()))
			{
				throw std::runtime_error(
				    "Blueprint struct metadata must describe reflected fields without native layout.");
			}
		}
	}
}

struct Bundle
{
	std::string ManifestHash;
	Json Options;
	Json Blueprints;
	Json Inputs;
};

Bundle ReadBundle(const UEHookTarget& Target, const Roots& Files)
{
	RequireCommits(Target);
	const auto Directory = fs::canonical(Path::FileSystemPath(Target.Metadata));
	const auto Bytes = File::ReadFile(Directory / "manifest.json");
	const auto Manifest = Json::parse(Bytes);
	if (Manifest.at("format") != Format || Manifest.at("schemaVersion") != 0 ||
	    Manifest.at("generatorVersion") != Generator || Manifest.at("sourceCommit") != Target.SourceCommit ||
	    Manifest.at("engine") != EngineIdentity(Target, Files) || Manifest.at("project") != Files.Encode(Files.Project))
	{
		throw std::runtime_error("Metadata schema, project, source commit or engine revision does not match.");
	}
	const auto IdentityDocument = Manifest.at("producer");
	UEHookTarget Producer = Target;
	Producer.Target = IdentityDocument.at("name").get<std::string>();
	Producer.Platform = IdentityDocument.at("platform").get<std::string>();
	Producer.Architecture = IdentityDocument.at("architecture").get<std::string>();
	Producer.Configuration = IdentityDocument.at("configuration").get<std::string>();
	const auto Read = [&](const char* Name)
	{
		const auto Payload = File::ReadFile(Path::ResolveGeneratedPath(Directory, Name));
		if (Manifest.at("payloads").at(Name) != Hash::HashBytes(Payload))
		{
			throw std::runtime_error("Metadata payload integrity check failed: " + std::string(Name));
		}
		return Json::parse(Payload);
	};
	Bundle Result{Hash::HashBytes(Bytes), Read("options.json"), Read("blueprints.json"), Read("inputs.json")};
	ValidateBlueprints(Result.Blueprints);
	const auto Targets = AllowedTargets(Result.Inputs.at("targetTypes"), Producer);
	if (Manifest.at("consumers") != Targets || std::ranges::find(Targets, Identity(Target)) == Targets.end())
	{
		throw std::runtime_error("Metadata producer does not cover the requested target.");
	}
	if (Result.Inputs.at("assetInventory") != AssetInventory(Files))
	{
		throw std::runtime_error("Metadata is stale: the project Blueprint discovery inputs have changed.");
	}
	if (Result.Options.at("SchemaVersion") != Schema::SnapshotVersion ||
	    Result.Options.at("Project") != Manifest.at("project") || Result.Inputs.at("sources") != SourceInputs(Files))
	{
		throw std::runtime_error("Metadata is stale: project sources, configuration or descriptors have changed.");
	}
	for (const auto& [Logical, Digest] : Result.Inputs.at("assets").items())
	{
		if (Digest != Hash::HashFile(Files.Resolve(Logical)))
		{
			throw std::runtime_error("Metadata is stale: Blueprint package dependency changed: " + Logical);
		}
	}
	const auto Current = ConfigInputs(Files, Result.Inputs.at("configRoots"), Target.Platform,
	                                  Producer.Architecture != Target.Architecture);
	const auto& Expected = Result.Inputs.at("config");
	if (Current != Expected)
	{
		std::string Changed;
		for (const auto& [Path, Digest] : Current.items())
		{
			if (!Expected.contains(Path) || Expected.at(Path) != Digest)
			{
				Changed = Path;
				break;
			}
		}
		for (const auto& [Path, Digest] : Expected.items())
		{
			if (Changed.empty() && !Current.contains(Path))
			{
				Changed = Path;
			}
		}
		throw std::runtime_error("Target configuration differs from the Editor metadata inputs: " + Changed);
	}
	return Result;
}

std::string RewriteLocation(const std::string& Location, const auto& Map)
{
	const auto Suffix = Location.rfind('(');
	return Suffix == Location.npos ? Map(Location) : Map(Location.substr(0, Suffix)) + Location.substr(Suffix);
}

void WriteChanged(const fs::path& Output, const std::string& Content)
{
	if (!fs::is_regular_file(Path::FileSystemPath(Output)) || File::ReadFile(Output) != Content)
	{
		File::WriteFileAtomically(Output, Content);
	}
}

void WriteBundle(const UEHookTarget& Producer, const Roots& Files, const fs::path& Output, const Json& Types,
                 const Json& SourceBefore, const Json& AssetsBefore, Json Options, Json Blueprints)
{

	const auto Targets = AllowedTargets(Types, Producer);
	ValidateBlueprints(Blueprints);
	Json ConfigRoots = Json::array();
	for (const auto& Item : Options.at("ConfigRoots"))
	{
		const fs::path Root = Path::PathFromUtf8(Item.get<std::string>());
		std::error_code Error;
		// Missing or unreadable config directories have nothing to watch.
		if (!fs::is_directory(Root, Error))
		{
			continue;
		}
		ConfigRoots.push_back(Files.Encode(Root));
	}
	auto SourceAfter = SourceInputs(Files);
	if (SourceBefore != SourceAfter || AssetsBefore != AssetInventory(Files))
	{
		throw std::runtime_error("Project inputs changed during metadata preparation.");
	}
	Json Inputs = {
	    {"sources", std::move(SourceAfter)}, {"assets", Json::object()},
	    {"assetInventory", AssetsBefore},    {"targetTypes", Types},
	    {"configRoots", ConfigRoots},        {"config", ConfigInputs(Files, ConfigRoots, Producer.Platform, false)}};
	for (auto& Item : Blueprints.at("inputs"))
	{
		const auto Path = Path::PathFromUtf8(Item.get<std::string>());
		const auto Logical = Files.Encode(Path);
		Inputs["assets"][Logical] = Hash::HashFile(Path);
		Item = Logical;
	}
	for (auto& Type : Blueprints.at("types"))
	{
		Type["file"] = Files.Encode(Path::PathFromUtf8(ContextDocument::Text(Type, "file")));
	}
	Options["Project"] = Files.Encode(Files.Project);
	Options.erase("ConfigRoots");
	Options.erase("InputFiles");
	for (auto& Redirect : Options.at("FunctionRedirects"))
	{
		Redirect["Location"] = RewriteLocation(ContextDocument::Text(Redirect, "Location"), [&](const std::string& Path)
		                                       { return Files.Encode(BuildTool::Path::PathFromUtf8(Path)); });
	}

	Json Manifest = {{"format", Format},
	                 {"schemaVersion", 0},
	                 {"generatorVersion", Generator},
	                 {"project", Options.at("Project")},
	                 {"engine", EngineIdentity(Producer, Files)},
	                 {"sourceCommit", Producer.SourceCommit},
	                 {"producer", Identity(Producer)},
	                 {"consumers", Targets},
	                 {"payloads", Json::object()}};
	fs::create_directories(Path::FileSystemPath(Output));
	const Json Payload[]{std::move(Options), std::move(Blueprints), std::move(Inputs)};
	for (std::size_t Index = 0; Index < std::size(Payloads); ++Index)
	{
		const auto Bytes = Payload[Index].dump(2) + '\n';
		Manifest["payloads"][Payloads[Index]] = Hash::HashBytes(Bytes);
		WriteChanged(Output / Payloads[Index], Bytes);
	}
	WriteChanged(Output / "manifest.json", Manifest.dump(2) + '\n');
	(void)ReadBundle(Producer, Files);
}

} // namespace

void MetadataBundle::Prepare(const UEHookTarget& Producer, EPhase Phase)
{
	RequireCommits(Producer);
	if (Producer.Platform != Tools::UnrealHost::Platform || Producer.Architecture != Tools::UnrealHost::Architecture ||
	    Producer.Configuration != "Development")
	{
		throw std::runtime_error("Metadata export requires a native Development Editor.");
	}
	const Roots Files{fs::canonical(Path::FileSystemPath(Producer.Project)),
	                  UEInvocation::EngineDirectory(Producer.Engine)};
	const auto Output = fs::weakly_canonical(Path::FileSystemPath(Producer.Metadata));
	fs::create_directories(Path::FileSystemPath(Output.parent_path()));
	const BuildLock Lock(Output);
	std::string CachedTargetType;
	try
	{
		CachedTargetType = ReadBundle(Producer, Files).Inputs.at("targetTypes").at(Producer.Target).get<std::string>();
	}
	catch (const std::exception& Error)
	{
		std::cerr << "UMF metadata preparation: " << Error.what() << '\n';
	}
	if (!CachedTargetType.empty())
	{
		if (CachedTargetType != "Editor")
		{
			throw std::runtime_error("Metadata preparation requires an Editor target. Use 'ModTool build "
			                         "build-target-from-metadata' for a Game.");
		}
		std::cerr << "UMF metadata bundle is current.\n";
		return;
	}

	const auto Editor = Phase == EPhase::Bootstrap ? fs::path{} : UEInvocation::Editor(Files.Engine);
	const auto SourceBefore = SourceInputs(Files);
	const auto BootstrapPath = Files.Project.parent_path() / "Intermediate/ModTools/HookBuild" / Producer.Target /
	                           Producer.Platform / Producer.Configuration / Producer.Architecture /
	                           "editor-bootstrap.json";
	const auto DescribeBootstrap = [&]
	{
		const auto Receipt = UEInvocation::Receipt(Files.Project, Producer);
		const auto Record = ContextDocument::ReadJson(Receipt);
		if (Record.at("TargetType") != "Editor" ||
		    Path::ResolvePath(Receipt.parent_path(), ContextDocument::Text(Record, "Project")) != Files.Project)
		{
			throw std::runtime_error("Metadata bootstrap requires the UBT Editor receipt for the selected project.");
		}
		return Json{{"target", Identity(Producer)},
		            {"project", Path::PathToUtf8(Files.Project)},
		            {"engine", Path::PathToUtf8(Files.Engine)},
		            {"commit", Producer.SourceCommit},
		            {"engineCommit", Producer.EngineCommit},
		            {"sources", Hash::HashBytes(SourceBefore.dump())},
		            {"receipt", Hash::HashFile(Receipt)}};
	};
	const auto BootstrapReady = [&]
	{
		try
		{
			return fs::is_regular_file(Path::FileSystemPath(BootstrapPath)) &&
			       ContextDocument::ReadJson(BootstrapPath) == DescribeBootstrap();
		}
		catch (const std::exception&)
		{
			return false;
		}
	};
	if (Phase == EPhase::Export || Phase == EPhase::ExistingEditor)
	{
		// The caller already built the Editor with UBT.
		const auto NativeReceipt = DescribeBootstrap();
		if (Phase == EPhase::Export && fs::is_regular_file(Path::FileSystemPath(BootstrapPath)) &&
		    ContextDocument::ReadJson(BootstrapPath) != NativeReceipt)
		{
			throw std::runtime_error("The recorded Editor bootstrap is stale. Rebuild the Editor before exporting.");
		}
	}
	else if (!BootstrapReady())
	{
		UEHookBuild::Run(Producer);
		WriteChanged(BootstrapPath, DescribeBootstrap().dump(2) + '\n');
	}
	if (Phase == EPhase::Bootstrap)
	{
		return;
	}

	const auto AssetsBefore = AssetInventory(Files);
	const auto Temporary = Output.parent_path() / (".mbt-stage-" + TemporaryName::UniqueSuffix());
	fs::create_directory(Path::FileSystemPath(Temporary));
	const OwnedStage Stage{Temporary, Output.parent_path()};
	const auto Types = DiscoverTargetTypes(Files, Stage.Path / "targets.json", true);
	const auto RawOptions = Stage.Path / "options.json";
	const auto RawBlueprints = Stage.Path / "blueprints.json";
	std::vector<std::string> Arguments{Path::PathToUtf8(Files.Project),
	                                   "-run=ModExportBlueprints",
	                                   "-Output=" + Path::PathToUtf8(RawBlueprints),
	                                   "-OptionsOutput=" + Path::PathToUtf8(RawOptions),
	                                   "-abslog=" + Path::PathToUtf8(Output.parent_path() / "metadata-export.log"),
	                                   "-unattended",
	                                   "-nullrhi",
	                                   "-nosound",
	                                   "-nosplash",
	                                   "-SkipCompile",
	                                   "-noP4",
	                                   "-stdout",
	                                   "-FullStdOutLogOutput",
	                                   "-ddc=InstalledNoZenLocalFallback"};
	if (Producer.Platform == "Mac")
	{
		// LaunchMac can display a hardware prompt before the headless commandlet starts.
		// Keep early TraceLog callbacks on the main thread while thread-local memory tracking initializes.
		Arguments.insert(Arguments.end(), {"-skipminspeccheck", "-buildmachine", "-notracethreading"});
	}
	UEInvocation::Run(Editor, Arguments, Files.Project.parent_path(), ProcessEnvironment::CaptureEnvironment(),
	                  "metadata commandlet");

	WriteBundle(Producer, Files, Output, Types, SourceBefore, AssetsBefore, ContextDocument::ReadJson(RawOptions),
	            ContextDocument::ReadJson(RawBlueprints));
}

Json MetadataBundle::EditorInputs(const UEHookTarget& Producer)
{
	const Roots Files{fs::canonical(Path::FileSystemPath(Producer.Project)),
	                  UEInvocation::EngineDirectory(Producer.Engine)};
	return {{"sources", SourceInputs(Files)}, {"assets", AssetInventory(Files)}};
}

void MetadataBundle::ImportEditorExports(const UEHookTarget& Producer, const fs::path& Directory, const Json& Types,
                                         const Json& Before)
{
	if (!Producer.bLocalMetadata)
	{
		throw std::runtime_error("A running Editor can only produce local Metadata Bundles.");
	}
	const Roots Files{fs::canonical(Path::FileSystemPath(Producer.Project)),
	                  UEInvocation::EngineDirectory(Producer.Engine)};
	const BuildLock Lock(Producer.Metadata);
	WriteBundle(Producer, Files, Producer.Metadata, Types, Before.at("sources"), Before.at("assets"),
	            ContextDocument::ReadJson(Directory / "MetadataOptions.json"),
	            ContextDocument::ReadJson(Directory / "BlueprintExports.json"));
}

Json MetadataBundle::ProcessNativeBuild(const Json& Request)
{
	ContextDocument::RequireFormat(Request, "UMF.NativeBuildMetadata");
	const auto Project =
	    fs::canonical(Path::FileSystemPath(Path::PathFromUtf8(ContextDocument::Text(Request, "project"))));
	const auto Engine = UEInvocation::EngineDirectory(Path::PathFromUtf8(ContextDocument::Text(Request, "engine")));
	const auto ReadTarget = [&](const char* Key)
	{
		const auto& Value = Request.at(Key);
		UEHookTarget Target;
		Target.Engine = Engine;
		Target.Project = Project;
		Target.Target = ContextDocument::Text(Value, "name");
		Target.Platform = ContextDocument::Text(Value, "platform");
		Target.Architecture = Tools::GameTarget::Architecture(ContextDocument::Text(Value, "architecture"));
		Target.Configuration = ContextDocument::Text(Value, "configuration");
		Target.bLocalMetadata = true;
		(void)UEHookBuild::MetadataInputs(Target);
		return Target;
	};
	const auto Phase = ContextDocument::Text(Request, "phase");
	auto Target = ReadTarget("target");
	auto Editor = ReadTarget("editor");
	Editor.Metadata = Project.parent_path() / "Intermediate/ModTools/Metadata/Local" / Editor.Target / Editor.Platform /
	                  Editor.Architecture;
	Target.Metadata = Editor.Metadata;
	const auto Destination = UEHookBuild::MetadataInputs(Target);
	const auto Finish = [](Json Result)
	{
		SaveInputHashCaches();
		return Result;
	};
	if (Phase == "reuse")
	{
		try
		{
			Consume(Target, Destination);
			return Finish({{"ready", true}});
		}
		catch (const std::exception& Error)
		{
			std::cerr << "UMF: native build is refreshing metadata: " << Error.what() << '\n';
			return Finish({{"ready", false}});
		}
	}
	const auto Snapshot = Path::PathFromUtf8(ContextDocument::Text(Request, "snapshot"));
	if (Phase == "capture")
	{
		return Finish(EditorInputs(Editor));
	}
	if (Phase == "import")
	{
		ImportEditorExports(Editor, Snapshot, Request.at("types"), Request.at("before"));
		Consume(Target, Destination);
		return Finish({{"ready", true}});
	}
	throw std::runtime_error("Unknown native build metadata phase: " + Phase);
}

void MetadataBundle::Validate(const UEHookTarget& Target)
{
	const Roots Files{fs::canonical(Path::FileSystemPath(Target.Project)),
	                  UEInvocation::EngineDirectory(Target.Engine)};
	(void)ReadBundle(Target, Files);
}

Json MetadataBundle::QueryTargets(const UEHookTarget& Target, const fs::path& Output, bool bIncludeNonDefault)
{
	return DiscoverTargetTypes(
	    {fs::canonical(Path::FileSystemPath(Target.Project)), UEInvocation::EngineDirectory(Target.Engine)}, Output,
	    bIncludeNonDefault);
}

void MetadataBundle::Consume(const UEHookTarget& Target, const fs::path& Destination)
{
	const auto Started = std::chrono::steady_clock::now();
	const Roots Files{fs::canonical(Path::FileSystemPath(Target.Project)),
	                  UEInvocation::EngineDirectory(Target.Engine)};
	auto [ManifestHash, Options, Blueprints, Inputs] = ReadBundle(Target, Files);
	const auto Local = [&](const std::string& Path) { return BuildTool::Path::PathToUtf8(Files.Resolve(Path)); };
	Options["Project"] = Path::PathToUtf8(Files.Project);
	Options["ConfigRoots"] = Json::array();
	Options["InputFiles"] = Json::array();
	Options["Inputs"] = Json::object();
	for (const auto& Key : {"sources", "config"})
	{
		for (const auto& [Logical, Digest] : Inputs.at(Key).items())
		{
			const auto Input = Files.Resolve(Logical);
			const auto Absolute = Path::PathToUtf8(Input);
			if (!Options["Inputs"].contains(Absolute))
			{
				std::ostringstream Hex;
				Hex << std::hex << std::setfill('0') << std::setw(16) << Schema::Fingerprint(File::ReadFile(Input));
				Options["Inputs"][Absolute] = Hex.str();
				Options["InputFiles"].push_back(Absolute);
			}
		}
	}
	for (auto& Redirect : Options.at("FunctionRedirects"))
	{
		Redirect["Location"] = RewriteLocation(ContextDocument::Text(Redirect, "Location"), Local);
	}
	for (auto& Input : Blueprints.at("inputs"))
	{
		Input = Local(Input.get<std::string>());
	}
	for (auto& Type : Blueprints.at("types"))
	{
		Type["file"] = Local(ContextDocument::Text(Type, "file"));
	}
	fs::create_directories(Path::FileSystemPath(Destination));
	WriteChanged(Destination / "MetadataOptions.json", Options.dump(2) + '\n');
	WriteChanged(Destination / "BlueprintExports.json", Blueprints.dump(2) + '\n');
	WriteChanged(Destination / "bundle.sha256", ManifestHash + '\n');
	const auto Seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - Started).count();
	std::cerr << "UMF timing metadata validation " << Seconds << " s\n";
}
} // namespace Mod::BuildTool
