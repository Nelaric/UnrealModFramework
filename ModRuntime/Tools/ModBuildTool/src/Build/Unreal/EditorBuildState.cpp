// Copyright (c) 2026 Nelaric Contributors
#include "EditorBuildState.h"

#include "Common/Files/ExportModules.h"
#include "Common/Files/File.h"
#include "Common/Files/Path.h"
#include "Common/Files/PathName.h"
#include "Common/Files/ProjectDescriptor.h"
#include "Common/Files/WatchedFiles.h"
#include "Common/Hash/Hash.h"
#include "ModBuildTool/src/Binary/BinaryInspector.h"
#include "ModBuildTool/src/Build/CompilerDependencies.h"
#include "ModBuildTool/src/Build/ContextDocument.h"
#include "ModBuildTool/src/Build/Unreal/UEHookBuild.h"
#include "ModBuildTool/src/Build/Unreal/UEInvocation.h"

#include <algorithm>
#include <array>
#include <set>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#include "Common/Process/Handle.h"
#endif

namespace Mod::BuildTool
{
namespace
{
constexpr const char* Format = "UMF.EditorBuildState";

fs::path StateDirectory(const UEHookTarget& Target)
{
	for (const auto* Name : {&Target.Target, &Target.Platform, &Target.Configuration})
	{
		if (Name->empty() ||
		    Name->find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != Name->npos)
		{
			throw std::runtime_error("Invalid Editor build target identifier.");
		}
	}
	return Target.Project.parent_path() / "Intermediate/ModTools/EditorState" / Target.Target / Target.Platform /
	       Target.Configuration;
}

fs::path Receipt(const UEHookTarget& Target)
{
	if (!Target.Architecture.empty())
	{
		return UEInvocation::Receipt(Target.Project, Target);
	}
	const auto Binaries = Target.Project.parent_path() / "Binaries" / Target.Platform;
	if (!fs::is_directory(Path::FileSystemPath(Binaries)))
	{
		return {};
	}
	std::set<fs::path> Matching;
	for (const auto& Entry : fs::directory_iterator(Path::FileSystemPath(Binaries)))
	{
		if (!Entry.is_regular_file() || Entry.path().extension() != ".target")
		{
			continue;
		}
		const auto Document = ContextDocument::ReadJson(Entry.path());
		if (Document.at("TargetName") == Target.Target && Document.at("Platform") == Target.Platform &&
		    Document.at("Configuration") == Target.Configuration && Document.at("TargetType") == "Editor")
		{
			const auto Architecture = ContextDocument::Text(Document, "Architecture");
			if (Architecture == "x64" || Architecture == "arm64")
			{
				auto Selected = Target;
				Selected.Architecture = Architecture;
				Matching.insert(UEInvocation::Receipt(Target.Project, Selected));
			}
		}
	}
	return Matching.size() == 1 ? *Matching.begin() : fs::path{};
}

bool IsUnder(const fs::path& File, const fs::path& Root)
{
	const auto Relative = File.lexically_relative(Root);
	return !Relative.empty() && *Relative.begin() != "..";
}

fs::path ProductPath(const UEHookTarget& Target, std::string_view Value)
{
	if (Value.starts_with("$(ProjectDir)/"))
	{
		return Path::ResolvePath(Target.Project.parent_path(), Value.substr(14));
	}
	if (Value.starts_with("$(EngineDir)/"))
	{
		return Path::ResolvePath(Target.Engine, Value.substr(13));
	}
	const auto Path = BuildTool::Path::PathFromUtf8(Value);
	if (!Path.is_absolute())
	{
		throw std::runtime_error("Unexpected path in the Editor receipt: " + std::string(Value));
	}
	return BuildTool::Path::ResolvePath({}, Value);
}

#ifdef _WIN32
bool IsLiveCodingActive(const fs::path& Executable)
{
	auto Name = Executable.native();
	std::ranges::replace_if(Name, [](wchar_t Char) { return Char == L'/' || Char == L'\\' || Char == L':'; }, L'+');
	const auto MutexName = L"Global\\LiveCoding_" + Name;
	const Handle Mutex{OpenMutexW(SYNCHRONIZE, FALSE, MutexName.c_str())};
	return Mutex.Value || GetLastError() != ERROR_FILE_NOT_FOUND;
}
#endif

void RetryEditorBuildRecord(const UEHookTarget& Target, const fs::path& State)
{
	// The SDK coordinator records explicitly after its own update. Only UBT's pre-build command needs a retry.
	if (!Target.Architecture.empty())
	{
		return;
	}
	const auto File = Receipt(Target);
	if (File.empty())
	{
		return;
	}
	const auto Existing = ContextDocument::ReadJson(File);
	const auto Architecture = ContextDocument::Text(Existing, "Architecture");
	if (fs::is_regular_file(Path::FileSystemPath(State / (Architecture + ".json"))))
	{
		return;
	}
#ifdef _WIN32
	// UBT rejects even a post-build-only action while the target has an active Live Coding session.
	if (IsLiveCodingActive(ProductPath(Target, ContextDocument::Text(Existing, "Launch"))))
	{
		return;
	}
#endif
	const auto Build = Target.Project.parent_path() / "Intermediate/Build" / Target.Platform;
	const auto Relative = fs::path(Target.Target) / Target.Configuration;
	for (const auto& Directory : {Build / Relative, Build / Architecture / Relative})
	{
		if (!fs::is_directory(Path::FileSystemPath(Directory)))
		{
			continue;
		}
		for (const auto& Entry : fs::directory_iterator(Path::FileSystemPath(Directory)))
		{
			const auto& Stamp = Entry.path();
			if (Stamp.extension() != ".ran" || !Path::PathToUtf8(Stamp.filename()).starts_with("PostBuild-") ||
			    !Entry.is_regular_file())
			{
				continue;
			}
			const auto Script = fs::path(Stamp).replace_extension();
			if ((Script.extension() == ".bat" || Script.extension() == ".sh") && fs::is_regular_file(Script) &&
			    File::ReadFile(Script).find(" record-editor-build ") != std::string::npos)
			{
				// The native action depends on the target receipt. Let UBT run it after checking the build graph.
				fs::remove(Stamp);
			}
		}
	}
}

void AddFile(Json& Files, const fs::path& File)
{
	const auto Key = Path::PathToUtf8(File);
	if (!Files.contains(Key))
	{
		Files[Key] = Hash::HashFile(File);
	}
}

void AddInputs(Json& Inputs, const fs::path& Root)
{
	if (!fs::is_directory(Path::FileSystemPath(Root)))
	{
		return;
	}
	for (auto Entry = fs::recursive_directory_iterator(Path::FileSystemPath(Root));
	     Entry != fs::recursive_directory_iterator(); ++Entry)
	{
		if (Entry->is_directory())
		{
			const auto Name = Tools::PathName::LowercaseName(Entry->path().filename());
			if ((Name != u8"build" && Tools::WatchedFiles::IsExcludedDirectory(Entry->path())) || Name == u8"content" ||
			    Name == u8"tools" || Name == u8"obj" || Name == u8"bin")
			{
				Entry.disable_recursion_pending();
			}
		}
		else if (Entry->is_regular_file())
		{
			if (Entry->path().filename() == "DefaultGameMod.ini")
			{
				continue;
			}
			const auto Ext = Entry->path().extension();
			if (Tools::WatchedFiles::IsSourceFile(Entry->path()) || Ext == ".cs" || Ext == ".csproj" ||
			    Ext == ".uplugin" || Ext == ".ini" || Ext == ".lib" || Ext == ".a")
			{
				AddFile(Inputs, Entry->path());
			}
		}
	}
}

Json SourceInputs(const UEHookTarget& Target)
{
	Json Files = Json::object();
	AddFile(Files, Target.Project);
	const auto Project = Target.Project.parent_path();
	for (const char* Name : {"Source", "Plugins", "Config", "Platforms", "Build"})
	{
		AddInputs(Files, Project / Name);
	}
	const auto Descriptor = Tools::ProjectDescriptor::Read(Target.Project);
	for (const auto& Directory : Tools::ProjectDescriptor::AdditionalPluginRoots(Target.Project, Descriptor))
	{
		AddInputs(Files, Directory);
	}
	for (const auto& Plugin : Tools::ExportModules::Discover(Target.Project).PluginDescriptors)
	{
		AddInputs(Files, Plugin.parent_path());
	}
	return Files;
}

fs::path FindUHTManifest(const UEHookTarget& Target, const std::string& Architecture, const Json& BuildVersion,
                         bool bRequireManifest)
{
	const auto Build = Target.Project.parent_path() / "Intermediate/Build" / Target.Platform;
	const auto Name = Target.Target + ".uhtmanifest";
	const auto TargetManifest = Build / Target.Target / Name;
	const auto Relative = fs::path(Target.Target) / Target.Configuration / Name;
	const auto ConfigurationManifest = Build / Relative;
	const auto ArchitectureManifest = Build / Architecture / Relative;
	const auto Major = BuildVersion.value("MajorVersion", 0);
	const auto Minor = BuildVersion.value("MinorVersion", 0);
	// UE 5.8 moved the manifest one level up. Prefer the layout of the build receipt when both exist.
	const bool bTargetManifest = Major > 5 || (Major == 5 && Minor >= 8);
	const auto Candidates = bTargetManifest ? std::array{TargetManifest, ConfigurationManifest, ArchitectureManifest}
	                                        : std::array{ConfigurationManifest, ArchitectureManifest, TargetManifest};
	const auto Manifest = std::ranges::find_if(Candidates, [](const fs::path& Candidate)
	                                           { return fs::is_regular_file(Path::FileSystemPath(Candidate)); });
	if (Manifest != Candidates.end())
	{
		return *Manifest;
	}
	if (bRequireManifest)
	{
		std::string Message = "No UHT manifest for Editor target " + Target.Target + ". Checked";
		for (const auto& Candidate : Candidates)
		{
			Message += "\n  " + Path::PathToUtf8(Candidate);
		}
		throw std::runtime_error(Message);
	}
	return {};
}

void AddUHTProducts(const UEHookTarget& Target, Json& Product, const std::string& Architecture,
                    const Json& BuildVersion, bool bRequireManifest = true)
{
	const auto Manifest = FindUHTManifest(Target, Architecture, BuildVersion, bRequireManifest);
	if (Manifest.empty())
	{
		return;
	}
	const auto Document = ContextDocument::ReadJson(Manifest);
	if (Document.at("TargetName") != Target.Target || !Document.at("Modules").is_array())
	{
		throw std::runtime_error("No matching UHT manifest for the Editor target.");
	}
	AddFile(Product, Manifest);
	// A project path and target name alone do not identify generated reflection.
	const auto Version = fs::path(Manifest).replace_extension(".uhtpath");
	if (bRequireManifest || fs::is_regular_file(Path::FileSystemPath(Version)))
	{
		AddFile(Product, Version);
	}
	for (const auto& Module : Document.at("Modules"))
	{
		const auto Base = Path::PathFromUtf8(ContextDocument::Text(Module, "BaseDirectory"));
		if (IsUnder(Base, Target.Engine))
		{
			continue;
		}
		const auto Output = Path::PathFromUtf8(ContextDocument::Text(Module, "OutputDirectory"));
		if (bRequireManifest)
		{
			for (const auto* Key : {"ClassesHeaders", "PublicHeaders", "InternalHeaders", "PrivateHeaders"})
			{
				for (const auto& Header : Module.at(Key))
				{
					AddFile(Product, Path::PathFromUtf8(Header.get<std::string>()));
				}
			}
		}
		else if (!fs::is_directory(Path::FileSystemPath(Output)))
		{
			continue;
		}
		for (const auto& Item : fs::directory_iterator(Path::FileSystemPath(Output)))
		{
			const auto Name = Path::PathToUtf8(Item.path().filename());
			if (Item.is_regular_file() && (Name.ends_with(".generated.h") || Name.ends_with(".gen.cpp")))
			{
				AddFile(Product, Item.path());
			}
		}
	}
}

void AddCompilerInputs(const UEHookTarget& Target, const Json& Modules, const std::string& Architecture,
                       Json& Dependencies)
{
	std::set<fs::path> Roots{Target.Project.parent_path()};
	for (const auto& Image : Modules)
	{
		auto Directory = Path::PathFromUtf8(Image.get<std::string>()).parent_path();
		while (Directory != Directory.root_path() && Directory.filename() != "Binaries")
		{
			Directory = Directory.parent_path();
		}
		if (Directory.filename() == "Binaries")
		{
			Roots.insert(Directory.parent_path());
		}
	}
	const auto Working = Target.Engine / "Source";
	const auto Read = [&](const fs::path& Root)
	{
		if (!fs::is_directory(Path::FileSystemPath(Root)))
		{
			return;
		}
		for (const auto& Entry : fs::recursive_directory_iterator(Path::FileSystemPath(Root)))
		{
			const auto Name = Path::PathToUtf8(Entry.path().filename());
			const bool bMsvc = Name.ends_with(".dep.json");
			if (!Entry.is_regular_file() || (!bMsvc && !Name.ends_with(".d")))
			{
				continue;
			}
			const auto Paths =
			    CompilerDependencies::ReadDependencyFile(Entry.path(), bMsvc ? "msvc-json" : "make", Working);
			for (const auto& Include : Paths)
			{
				const auto Leaf = Path::PathToUtf8(Include.filename());
				if (Tools::WatchedFiles::IsSourceFile(Include) && fs::is_regular_file(Path::FileSystemPath(Include)) &&
				    !Leaf.starts_with("Definitions.") && !Leaf.starts_with("SharedPCH.") &&
				    !Leaf.starts_with("Module."))
				{
					AddFile(Dependencies, Include);
				}
			}
		}
	};
	for (const auto& Root : Roots)
	{
		const auto Build = Root / "Intermediate/Build" / Target.Platform;
		for (const auto& App : {Target.Target, std::string("UnrealEditor")})
		{
			Read(Build / App / Target.Configuration);
			Read(Build / Architecture / App / Target.Configuration);
		}
	}
}

Json Describe(const UEHookTarget& Target, const fs::path& File)
{
	if (File.empty())
	{
		throw std::runtime_error("UBT did not produce a uniquely identifiable Editor receipt.");
	}
	const auto Receipt = ContextDocument::ReadJson(File);
	const auto Architecture = ContextDocument::Text(Receipt, "Architecture");
	const auto& BuildVersion = Receipt.at("Version");
	const auto BuildId = ContextDocument::Text(BuildVersion, "BuildId");
	if (Receipt.at("TargetType") != "Editor" || BuildId.empty())
	{
		throw std::runtime_error("UBT did not publish an Editor receipt with a Build ID.");
	}
	Json Products = Json::object();
	Json Modules = Json::object();
	std::set<fs::path> Binaries;
	AddFile(Products, File);
	const auto Launch = ProductPath(Target, ContextDocument::Text(Receipt, "Launch"));
	AddFile(Products, Launch);
	bool bEngineManifest = false;
	for (const auto& Entry : Receipt.at("BuildProducts"))
	{
		const auto Kind = ContextDocument::Text(Entry, "Type");
		if (Kind != "DynamicLibrary")
		{
			continue;
		}
		const auto Binary = ProductPath(Target, ContextDocument::Text(Entry, "Path"));
		if (!IsUnder(Binary, Target.Engine))
		{
			BinaryInspector::ValidateHostBinary(Binary, Target.Platform, Architecture, Kind);
			Binaries.insert(Binary);
			AddFile(Products, Binary);
		}
	}
	for (const auto& Entry : Receipt.at("BuildProducts"))
	{
		const auto Manifest = ProductPath(Target, ContextDocument::Text(Entry, "Path"));
		if (Manifest.extension() != ".modules")
		{
			continue;
		}
		if (IsUnder(Manifest, Target.Engine))
		{
			if (Manifest.stem().string().starts_with("UnrealEditor") &&
			    (Manifest.parent_path() == Launch.parent_path() ||
			     Manifest.parent_path() == Target.Engine / "Binaries" / Target.Platform))
			{
				if (ContextDocument::ReadJson(Manifest).at("BuildId") != BuildId)
				{
					throw std::runtime_error("The Engine module manifest and Editor receipt have different Build IDs.");
				}
				AddFile(Products, Manifest);
				bEngineManifest = true;
			}
			continue;
		}
		const auto Document = ContextDocument::ReadJson(Manifest);
		if (Document.at("BuildId") != BuildId)
		{
			throw std::runtime_error("Module manifest does not belong to the Editor receipt: " +
			                         Path::PathToUtf8(Manifest));
		}
		AddFile(Products, Manifest);
		for (const auto& [Name, Value] : Document.at("Modules").items())
		{
			const auto Filename = Path::PathFromUtf8(Value.get<std::string>());
			const auto Binary = Manifest.parent_path() / Filename;
			if (Filename.filename() != Filename || !Binaries.contains(Binary) || Modules.contains(Name))
			{
				throw std::runtime_error("The Editor receipt does not uniquely own module " + Name + ".");
			}
			Modules[Name] = Path::PathToUtf8(Binary);
		}
	}
	if (!bEngineManifest)
	{
		throw std::runtime_error("No Engine module manifest matches the Editor launch receipt.");
	}
	if (!Modules.contains("ModRuntimeEditor") || !Modules.contains("BlueprintIntegration"))
	{
		throw std::runtime_error("The Editor receipt is missing the UMF Editor modules.");
	}
	Json UHT = Json::object();
	AddUHTProducts(Target, UHT, Architecture, BuildVersion);
	return {{"format", Format},
	        {"schemaVersion", 1},
	        {"engine", EditorBuildState::EngineIdentity(Target.Engine)},
	        {"architecture", Architecture},
	        {"buildId", BuildId},
	        {"launch", Path::PathToUtf8(Launch)},
	        {"modules", std::move(Modules)},
	        {"products", std::move(Products)},
	        {"uht", std::move(UHT)}};
}
} // namespace

Json EditorBuildState::EngineIdentity(const fs::path& Engine)
{
	return {{"path", Path::PathToUtf8(Engine)},
	        {"version", Hash::HashFile(Engine / "Build/Build.version")},
	        {"ubt", Hash::HashFile(Engine / "Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll")},
	        {"uht", Hash::HashFile(Engine / "Binaries/DotNET/UnrealBuildTool/EpicGames.UHT.dll")}};
}

Json EditorBuildState::UHTOutputs(const UEHookTarget& Target)
{
	Json Outputs = Json::object();
	AddUHTProducts(Target, Outputs, Target.Architecture,
	               ContextDocument::ReadJson(Target.Engine / "Build/Build.version"), false);
	return Outputs;
}

void EditorBuildState::Capture(const UEHookTarget& Target)
{
	const auto Directory = StateDirectory(Target);
	File::WriteFileAtomically(
	    Directory / "inputs.json",
	    Json{{"engine", EngineIdentity(Target.Engine)}, {"sources", SourceInputs(Target)}}.dump());
	RetryEditorBuildRecord(Target, Directory);
}

void EditorBuildState::Record(const UEHookTarget& Target)
{
	const auto Directory = StateDirectory(Target);
	const auto Inputs = ContextDocument::ReadJson(Directory / "inputs.json");
	auto Build = Describe(Target, Receipt(Target));
	if (Inputs.at("engine") != Build.at("engine") || Inputs.at("sources") != SourceInputs(Target))
	{
		throw std::runtime_error("Editor sources or engine changed during the UBT build.");
	}
	Build["sources"] = Inputs.at("sources");
	Build["compilerInputs"] = Json::object();
	AddCompilerInputs(Target, Build.at("modules"), ContextDocument::Text(Build, "architecture"),
	                  Build["compilerInputs"]);
	const auto Witness = Directory / (ContextDocument::Text(Build, "architecture") + ".json");
	Json Previous;
	try
	{
		if (fs::is_regular_file(Path::FileSystemPath(Witness)))
		{
			Previous = ContextDocument::ReadJson(Witness);
		}
	}
	catch (const std::exception&)
	{
		// The current UBT receipt and its products provide the new evidence.
	}
	if (Previous.is_object() && Previous.value("products", Json::object()) == Build.at("products") &&
	    (Previous.value("sources", Json::object()) != Build.at("sources") ||
	     Previous.value("compilerInputs", Build.at("compilerInputs")) != Build.at("compilerInputs")))
	{
		const auto Started = fs::last_write_time(Path::FileSystemPath(Directory / "inputs.json"));
		bool bUpdated = false;
		for (const auto& Module : Build.at("modules"))
		{
			bUpdated |=
			    fs::last_write_time(Path::FileSystemPath(Path::PathFromUtf8(Module.get<std::string>()))) >= Started;
		}
		if (!bUpdated)
		{
			throw std::runtime_error("Source inputs changed but UBT did not update an Editor module.");
		}
	}
	File::WriteFileAtomically(Witness, Build.dump(2) + '\n');
}

bool EditorBuildState::HasEvidence(const UEHookTarget& Target)
{
	return fs::is_regular_file(Path::FileSystemPath(StateDirectory(Target) / (Target.Architecture + ".json")));
}

Json EditorBuildState::Validate(const UEHookTarget& Target)
{
	const auto Record = StateDirectory(Target) / (Target.Architecture + ".json");
	if (!HasEvidence(Target))
	{
		throw std::runtime_error("UBT has not recorded a verifiable build for this Editor target.");
	}
	const auto Saved = ContextDocument::ReadJson(Record);
	const auto Sources = SourceInputs(Target);
	auto Current = Describe(Target, Receipt(Target));
	Current["sources"] = Sources;
	Current["compilerInputs"] = Json::object();
	for (const auto& [Name, Digest] : Saved.at("compilerInputs").items())
	{
		const auto Input = Path::PathFromUtf8(Name);
		if (const auto Existing = Sources.find(Name); Existing != Sources.end())
		{
			Current["compilerInputs"][Name] = *Existing;
		}
		else
		{
			AddFile(Current["compilerInputs"], Input);
		}
	}
	if (Current != Saved)
	{
		throw std::runtime_error("Editor sources, engine, UHT output or receipt binaries differ from the last build.");
	}
	return Current;
}
} // namespace Mod::BuildTool
