// Copyright (c) 2026 Nelaric Contributors
/** @file UEHookBuild.cpp
 * @brief Coordinates native builds and tracks their linked contracts.
 */
#include "UEHookBuild.h"

#include "Contracts/ArtifactProtocol.h"
#include "Host/Files/BuildLock.h"
#include "Host/Files/Executable.h"
#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "Host/Files/TemporaryName.h"
#include "Host/Resources.h"
#include "Common/Hash/Hash.h"
#include "Common/Process/BuildProgress.h"
#include "Host/Process/ProcessEnvironment.h"
#include "Target/Binary/BinaryInspector.h"
#include "Target/GameTarget.h"
#include "Unreal/UnrealHost.h"
#include "HostBuild/ArchiveBuild/ContextDocument.h"
#include "HostBuild/ArchiveBuild/OwnedStage.h"
#include "HostBuild/Unreal/MetadataBundle.h"
#include "HostBuild/Unreal/UEBuildAdapter.h"
#include "HostBuild/Unreal/UEHookActions.h"
#include "HostBuild/Unreal/UEInvocation.h"
#include "HostBuild/Unreal/UETargetReceipt.h"

#include <algorithm>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <map>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Mod::BuildTool
{
namespace
{
constexpr std::string_view UBTEntry = "Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll";

/// Prevents the next build from linking generated unity objects from two UHT passes.
void InvalidateGeneratedObjects(const fs::path& Project, const UEHookTarget& Target)
{
	if (Target.Platform != "Win64")
	{
		return;
	}
	// Shared Editors compile under UnrealEditor, unique builds under the target name.
	const auto Receipt = ContextDocument::ReadJson(UEInvocation::Receipt(Project, Target));
	const auto Launch = Path::PathToUtf8(Path::PathFromUtf8(Receipt.value("Launch", "")).stem());
	const auto App = Launch == "UnrealEditor" || Launch.starts_with("UnrealEditor-") ? "UnrealEditor" : Target.Target;
	const auto Root = Project.parent_path() / "Intermediate" / "Build" / Target.Platform / Target.Architecture / App /
	                  Target.Configuration;
	const auto Native = Path::FileSystemPath(Root);
	if (!fs::is_directory(Native) || !Path::SamePath(fs::canonical(Native), Root))
	{
		return;
	}
	for (auto It = fs::recursive_directory_iterator(Native); It != fs::recursive_directory_iterator(); ++It)
	{
		if (It->is_directory() && Path::IsDirectoryLink(It->path()))
		{
			It.disable_recursion_pending();
			continue;
		}
		const auto Name = Path::PathToUtf8(It->path().filename());
		if (Name.starts_with("Module.") && Name.find(".gen.") != std::string::npos && Name.ends_with(".cpp.obj") &&
		    fs::is_regular_file(It->symlink_status()))
		{
			fs::remove(It->path());
		}
	}
}

struct HookSnapshot
{
	std::string MapHash;
	UEHookSources Sources;
	/// Content bound to this build even if it has no hook sources.
	std::string ContentDigest;
	bool operator==(const HookSnapshot&) const = default;
};

/** @brief Captures the generated inputs before or after a native build.
 * @param Generated Directory holding the target generation.
 * @param Game Project name used by the generation manifest.
 * @param Target UBT variant selected for compilation.
 * @return Hook substitutions and the optional loader content identity.
 * @throws std::runtime_error If the manifest or sources are stale.
 */
HookSnapshot ReadHookSources(const fs::path& Generated, const std::string& Game, const UEHookTarget& Target)
{
	const Json Manifest =
	    ContextDocument::ReadJson(Path::ResolveGeneratedPath(Generated, Game + ".generated-artifacts.json"));
	ContextDocument::RequireFormat(Manifest, Tools::ArtifactProtocol::GeneratedArtifacts.Name,
	                               Tools::ArtifactProtocol::GeneratedArtifacts.Version);
	if (Manifest.at("purpose") != "Host" || Manifest.at("status") != "Complete" ||
	    Manifest.at("target") != Target.Target || Manifest.at("platform") != Target.Platform ||
	    Manifest.at("configuration") != Target.Configuration || Manifest.at("architecture") != Target.Architecture)
	{
		throw std::runtime_error("The MHT generation does not match this UBT target.");
	}
	std::map<std::string, std::string> Files;
	for (const auto& Entry : Manifest.at("generatedFiles"))
	{
		if (!Files.emplace(ContextDocument::Text(Entry, "path"), ContextDocument::Text(Entry, "contentHash")).second)
		{
			throw std::runtime_error("Duplicate file in the MHT generation manifest.");
		}
	}
	HookSnapshot Snapshot;
	if (Manifest.contains("hostContentDigest"))
	{
		Snapshot.ContentDigest = ContextDocument::Text(Manifest, "hostContentDigest");
		Hash::RequireDigest(Snapshot.ContentDigest, "hostContentDigest");
	}
	const auto Map = Files.find("Diagnostics/HookSources.json");
	if (Map == Files.end())
	{
		return Snapshot;
	}
	const fs::path MapPath = Path::ResolveGeneratedPath(Generated, Map->first);
	const auto Bytes = File::ReadFile(MapPath);
	if (Hash::HashBytes(Bytes) != Map->second)
	{
		throw std::runtime_error("The MHT Hook source map changed after generation.");
	}
	const auto SourceMap = Json::parse(Bytes);
	ContextDocument::RequireFormat(SourceMap, "UMF.HookSourceMap");
	const fs::path CopiesRoot = Path::ResolveGeneratedPath(Generated, "Diagnostics/HookSources");
	Snapshot.MapHash = Map->second;
	for (const auto& Entry : SourceMap.at("units"))
	{
		const fs::path Source =
		    fs::canonical(Path::FileSystemPath(Path::PathFromUtf8(ContextDocument::Text(Entry, "source"))));
		const std::string Name = ContextDocument::Text(Entry, "generated");
		const fs::path Copy = Path::ResolveGeneratedPath(Generated, Name);
		const fs::path Relative = Copy.lexically_relative(CopiesRoot);
		const std::string GeneratedHash = ContextDocument::Text(Entry, "generatedHash");
		const auto Listed = Files.find(Name);
		if (Relative.empty() || Relative == "." || *Relative.begin() == ".." || Listed == Files.end() ||
		    Listed->second != GeneratedHash || Hash::HashFile(Copy) != GeneratedHash ||
		    Hash::HashFile(Source) != ContextDocument::Text(Entry, "sourceHash") ||
		    !Snapshot.Sources.emplace(Source, UEHookSource{Copy, GeneratedHash}).second)
		{
			throw std::runtime_error("Invalid or stale MHT Hook source substitution for " + Path::PathToUtf8(Source) +
			                         ".");
		}
	}
	return Snapshot;
}

void ReuseObjects(UEHookObjects& Objects, const UEHookSources& Sources, const fs::path& Receipt)
{
	if (Objects.size() == Sources.size())
	{
		return;
	}
	const Json Previous =
	    fs::is_regular_file(Path::FileSystemPath(Receipt)) ? ContextDocument::ReadJson(Receipt) : Json::object();
	std::map<fs::path, const Json*> BySource;
	for (const auto& [Key, Entry] : Previous.items())
	{
		BySource.emplace(Path::ResolvePath(Receipt.parent_path(), Key), &Entry);
	}
	for (const auto& [Source, Unit] : Sources)
	{
		if (Objects.contains(Source))
		{
			continue;
		}
		const auto Cached = BySource.find(Source);
		if (Cached != BySource.end())
		{
			const auto& Entry = *Cached->second;
			const auto Object = Path::PathFromUtf8(Entry.value("object", ""));
			if (Entry.value("generatedHash", "") == Unit.GeneratedHash &&
			    fs::is_regular_file(Path::FileSystemPath(Object)) &&
			    Hash::HashFile(Object) == Entry.value("objectHash", ""))
			{
				Objects.emplace(Source, Object);
				continue;
			}
		}
		throw std::runtime_error("UBT omitted the required Hook compile for " + Path::PathToUtf8(Source) +
		                         ". Use 'ModTool build build-target-from-metadata' with --build-mode rebuild.");
	}
}
fs::path TargetVariant(const UEHookTarget& Target)
{
	for (const auto* Identifier : {&Target.Target, &Target.Platform, &Target.Configuration, &Target.Architecture})
	{
		if (Identifier->empty() ||
		    Identifier->find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") !=
		        std::string::npos)
		{
			throw std::runtime_error("Supply valid UBT target, platform, configuration, and architecture identifiers.");
		}
	}
	return fs::path(Target.Target) / Target.Platform / Target.Configuration / Target.Architecture;
}

struct UBTTarget
{
	explicit UBTTarget(const UEHookTarget& Target)
	    : Variant(TargetVariant(Target)), Engine(UEInvocation::EngineDirectory(Target.Engine)),
	      Project(fs::canonical(Path::FileSystemPath(Target.Project))),
	      ModTools(Project.parent_path() / "Intermediate/ModTools"),
	      HostTarget(ModTools / "ModHeaderTool/HostTargets" / Variant), Work(ModTools / "HookBuild" / Variant),
	      Environment(ProcessEnvironment::CaptureEnvironment()), Dotnet(UEInvocation::Dotnet(Engine, Environment))
	{
		if (!fs::is_regular_file(Path::FileSystemPath(Project)) || Project.extension() != ".uproject")
		{
			throw std::runtime_error("Supply an Unreal project .uproject file.");
		}
		fs::create_directories(Path::FileSystemPath(Work));
		Environment["UMF_MOD_TOOL_EXECUTABLE"] = Path::PathToUtf8(Executable::ExecutablePath());
		Environment["UMF_MBT_ACTION_EXPORT"] = Path::PathToUtf8(Project);
		Environment["UMF_NATIVE_TOOLS_READY"] = "1";
		Environment.erase("UMF_METADATA_INPUTS");
		Environment["UMF_RUNNING_MOD_TOOL_EXECUTABLE"] = Environment.at("UMF_MOD_TOOL_EXECUTABLE");
		Arguments = {Target.Target,
		             Target.Platform,
		             Target.Configuration,
		             "-Architecture=" + Target.Architecture,
		             "-Project=" + Path::PathToUtf8(Project),
		             "-WaitMutex",
		             "-NoEngineChanges",
		             "-MaxParallelActions=" + std::to_string(Mod::Platform::AvailableProcessors())};
		if (Target.Platform == "Linux" || Target.Platform == "LinuxArm64")
		{
			Arguments.emplace_back("-NoDumpSyms");
		}
		if (Target.Platform == "Win64")
		{
			for (const auto& [Name, Flag] : {std::pair{"UMF_MSVC_VERSION", "-CompilerVersion="},
			                                 std::pair{"UMF_WINDOWS_SDK_VERSION", "-WindowsSDKVersion="}})
			{
				if (const auto Value = Environment.find(Name); Value != Environment.end() && !Value->second.empty())
				{
					Arguments.emplace_back(std::string(Flag) + Value->second);
				}
			}
		}
	}

	std::vector<std::string> ExportArguments() const
	{
		std::vector<std::string> Export{Path::PathToUtf8(Engine / UBTEntry)};
		Export.insert(Export.end(), Arguments.begin(), Arguments.end());
		Export.push_back("-Log=" + Path::PathToUtf8(Work / "UBTBuild.log"));
		Export.emplace_back("-NoHotReloadFromIDE");
		return Export;
	}

	Json ReadTargetGraph(const fs::path& Output, std::string_view Step) const
	{
		auto Command = ExportArguments();
		Command.emplace_back("-Mode=JsonExport");
		Command.push_back("-OutputFile=" + Path::PathToUtf8(Output));
		Run(Command, Step);
		return ContextDocument::ReadJson(Output);
	}

	void Run(const std::vector<std::string>& Command, std::string_view Step) const
	{
		UEInvocation::Run(Dotnet, Command, Engine / "Source", Environment, Step);
	}

	void Execute(const fs::path& Actions)
	{
		Environment[Tools::UnrealHost::BuildMachineKey] = "1";
		std::vector<std::string> Execute{Path::PathToUtf8(Engine / UBTEntry), "-Mode=Execute",
		                                 "-Actions=" + Path::PathToUtf8(Actions),
		                                 "-Log=" + Path::PathToUtf8(Work / "UBTExecute.log"), "-NoUBA"};
		Execute.insert(Execute.end(), Arguments.begin(), Arguments.end());
		Run(Execute, "action execution");
	}

	fs::path Variant;
	fs::path Engine;
	fs::path Project;
	fs::path ModTools;
	fs::path HostTarget;
	fs::path Work;
	std::map<std::string, std::string> Environment;
	fs::path Dotnet;
	std::vector<std::string> Arguments;
};

} // namespace

bool UEHookBuild::UsesModFramework(const UEHookTarget& Target)
{
	const UBTTarget UBT(Target);
	const BuildLock Lock(UBT.Work / ".build", ".lock");
	const auto Graph = UBT.ReadTargetGraph(UBT.Work / "TargetGraph.json", "query ModFramework target modules");
	return Graph.at("Modules").contains("ModEnv");
}

void UEHookBuild::BuildWithoutExports(const UEHookTarget& Target)
{
	UBTTarget UBT(Target);
	UBT.Environment.erase("UMF_MBT_ACTION_EXPORT");
	std::vector<std::string> Arguments{Path::PathToUtf8(UBT.Engine / UBTEntry)};
	Arguments.insert(Arguments.end(), UBT.Arguments.begin(), UBT.Arguments.end());
	Arguments.insert(Arguments.end(), {"-NoHotReloadFromIDE", "-NoUBA", "-NoUBALocal"});
	Arguments.push_back("-Log=" + Path::PathToUtf8(UBT.Work / "UBTBuild.log"));
	Tools::BuildProgress Progress("ModTool build", 1);
	Progress.Advance("Build " + Target.Target + " with UBT");
	UBT.Run(Arguments, "Unreal target build");
	(void)UEInvocation::Receipt(UBT.Project, Target);
}

void UEHookBuild::RefreshEditor(const UEHookTarget& Target)
{
	UBTTarget UBT(Target);
	const BuildLock Lock(UBT.Work / ".build", ".lock");
	auto Command = UBT.ExportArguments();
	Command.insert(Command.end(), {"-UmfRefreshEditor", "-UmfDeferLinkedBindings", "-NoHotReload", "-IgnoreJunk"});
	UBT.Run(Command, "in-place Editor reflection update");
}

void UEHookBuild::GenerateContract(const UEHookTarget& Target, const fs::path& Root)
{
	UBTTarget UBT(Target);
	const BuildLock Lock(UBT.Work / ".build", ".lock");
	const auto Inputs = Root / "HostTargets" / UBT.Variant / "Metadata";
	MetadataBundle::Consume(Target, Inputs);
	UBT.Environment["UMF_METADATA_INPUTS"] = Path::PathToUtf8(Inputs);
	UBT.Environment["UMF_SDK_CONTRACT_ROOT"] = Path::PathToUtf8(Root);
	auto Command = UBT.ExportArguments();
	// JsonExport prepares the target and executes source generation only. It
	// neither launches target pre-build scripts nor replaces outdated binaries.
	Command.insert(Command.end(),
	               {"-Mode=JsonExport", "-ExecCodeGenActions", "-ForceHeaderGeneration", "-NoHotReload",
	                "-OutputFile=" + Path::PathToUtf8(Root / "HostTargets" / UBT.Variant / "TargetGraph.json")});
	const auto Record = Root / "HostTargets" / UBT.Variant / "watch.json";
	fs::remove(Path::FileSystemPath(Record));
	UBT.Run(Command, "UHT and native contract generation");
	if (!fs::is_regular_file(Path::FileSystemPath(Record)))
	{
		throw std::runtime_error("UHT did not generate the SDK contract for " + Target.Target + ".");
	}
}

void UEHookBuild::Run(const UEHookTarget& Target)
{
	if (Target.Mode != "normal" && Target.Mode != "rebuild" && Target.Mode != "bootstrap")
	{
		throw std::runtime_error("Unsupported Unreal target build mode.");
	}
	const bool bBootstrap = Target.Mode == "bootstrap";
	Tools::BuildProgress Progress("ModTool build", bBootstrap ? 1 : 3);
	Progress.Advance(bBootstrap ? "Build bootstrap Editor " + Target.Target
	                            : "Prepare " + Target.Target + " and discover UBT build actions");
	UBTTarget UBT(Target);
	const BuildLock Lock(UBT.Work / ".build", ".lock");
	auto Export = UBT.ExportArguments();
	if (bBootstrap)
	{
		Export.emplace_back("-MHTBootstrap");
		Export.emplace_back("-NoUBA");
		// A bootstrap UHT run skips MHT; never let it replace the outer makefile.
		Export.emplace_back("-NoUBTMakefiles");
		UBT.Run(Export, "bootstrap build");
		InvalidateGeneratedObjects(UBT.Project, Target);
		return;
	}

	const auto Inputs = UBT.HostTarget / "Metadata";
	MetadataBundle::Consume(Target, Inputs);
	UBT.Environment["UMF_METADATA_INPUTS"] = Path::PathToUtf8(Inputs);
	UEBuildAdapter::RefreshUEWatches(UBT.HostTarget / "watch.json");

	const auto Game = Path::PathToUtf8(UBT.Project.stem());
	const auto StagePath = UBT.Work / (".mbt-stage-" + TemporaryName::UniqueSuffix());
	if (!fs::create_directory(Path::FileSystemPath(StagePath)))
	{
		throw std::runtime_error("Cannot create a fresh UBT action stage.");
	}
	const OwnedStage Stage{StagePath, UBT.Work};
	const auto ActionsFile = Stage.Path / "Actions.json";
	const auto Receipt = UBT.Work / "objects.json";
	Export.push_back("-WriteOutdatedActions=" + Path::PathToUtf8(ActionsFile));
	if (Target.Mode == "rebuild")
	{
		Export.emplace_back("-Rebuild");
	}
	UBT.Run(Export, "action export");
	const auto Generated = fs::canonical(Path::FileSystemPath(UBT.ModTools / "ModHeaderTool/Generated" / UBT.Variant));
	const auto Sources = ReadHookSources(Generated, Game, Target);
	if (fs::is_regular_file(Path::FileSystemPath(Receipt)))
	{
		bool bInvalidated = false;
		const auto Previous = ContextDocument::ReadJson(Receipt);
		for (const auto& [Name, Entry] : Previous.items())
		{
			const auto Source = Path::ResolvePath(UBT.Project.parent_path(), Name);
			const auto Current = Sources.Sources.find(Source);
			if (Current != Sources.Sources.end() &&
			    Current->second.GeneratedHash == ContextDocument::Text(Entry, "generatedHash"))
			{
				continue;
			}
			const auto Object = Path::ResolvePath(UBT.Project.parent_path(), ContextDocument::Text(Entry, "object"));
			if (!fs::is_regular_file(Path::FileSystemPath(Object)) ||
			    Hash::HashFile(Object) != ContextDocument::Text(Entry, "objectHash"))
			{
				continue;
			}
			const auto Relative = Object.lexically_relative(UBT.Project.parent_path());
			if (Relative.empty() || *Relative.begin() == ".." ||
			    std::find(Relative.begin(), Relative.end(), "Intermediate") == Relative.end() ||
			    (Object.extension() != ".obj" && Object.extension() != ".o"))
			{
				throw std::runtime_error("A former Hook object is outside the project build products. "
				                         "Rebuild that target to clear its former Hook source.");
			}
			bInvalidated |= fs::remove(Path::FileSystemPath(Object));
		}
		if (bInvalidated)
		{
			std::cerr << "ModTool build: refreshing compile actions for changed or removed Hook sources.\n";
			fs::remove(Path::FileSystemPath(ActionsFile));
			UBT.Run(Export, "refresh stale Hook actions");
		}
	}
	Progress.Advance("Prepare automatic Hook inputs and run pending UBT actions");
	auto Graph = ContextDocument::ReadJson(ActionsFile);
	auto Objects = UEHookActions::Prepare(Graph, Sources.Sources, Stage.Path);
	ReuseObjects(Objects, Sources.Sources, Receipt);
	if (!Graph.at("Actions").empty())
	{
		File::WriteFileAtomically(ActionsFile, Graph.dump(2));
		UBT.Execute(ActionsFile);
	}
	Progress.Advance("Verify the target receipt and record the build outputs");
	if (ReadHookSources(Generated, Game, Target) != Sources)
	{
		throw std::runtime_error("The MHT Hook sources or host content changed during the build.");
	}
	const bool bDesktop = Tools::GameTarget::IsDesktopTarget(Target.Platform, Target.Architecture);
	const bool bMobile = Tools::GameTarget::IsMobileTarget(Target.Platform, Target.Architecture) &&
	                     (Target.Platform != "IOS" || std::string_view(Tools::UnrealHost::Platform) == "Mac");
	if (bDesktop || bMobile)
	{
		const auto Contexts = UBT.HostTarget / "watch.json";
		const auto Link = UEBuildAdapter::FinalizeUETarget(Contexts, UEInvocation::Receipt(UBT.Project, Target));
		if (!Link.is_object() || (!Sources.Sources.empty() && Link.at("binaries").empty()))
		{
			throw std::runtime_error("The UBT build did not verify a linked UMF host binding.");
		}
		if (Link.value("hostContentDigest", "") != Sources.ContentDigest ||
		    (!Sources.ContentDigest.empty() && !Link.contains("contentBinary")))
		{
			throw std::runtime_error("The linked ModLoader does not match the generated content contract.");
		}
	}

	Json Audit = Json::object();
	for (const auto& [Source, Object] : Objects)
	{
		Audit[Path::PathToUtf8(Source)] = {{"generatedHash", Sources.Sources.at(Source).GeneratedHash},
		                                   {"object", Path::PathToUtf8(Object)},
		                                   {"objectHash", Hash::HashFile(Object)}};
	}
	File::WriteFileAtomically(Receipt, Audit.dump(2) + '\n');
}

fs::path UEHookBuild::MetadataInputs(const UEHookTarget& Target)
{
	return fs::canonical(Path::FileSystemPath(Target.Project)).parent_path() /
	       "Intermediate/ModTools/ModHeaderTool/HostTargets" / TargetVariant(Target) / "Metadata";
}

void UEHookBuild::RewriteNativeCompileActions(const fs::path& Actions)
{
	auto Graph = ContextDocument::ReadJson(Actions);
	ContextDocument::RequireFormat(Graph, "UnrealBuildTool.CompileActions");
	const auto& Context = Graph.at("Target");
	UEHookTarget Target;
	Target.Project = Path::PathFromUtf8(ContextDocument::Text(Context, "Project"));
	Target.Target = ContextDocument::Text(Context, "Name");
	Target.Platform = ContextDocument::Text(Context, "Platform");
	Target.Configuration = ContextDocument::Text(Context, "Configuration");
	Target.Architecture = Tools::GameTarget::Architecture(ContextDocument::Text(Context, "Architecture"));
	const auto Project = fs::canonical(Path::FileSystemPath(Target.Project));
	const auto ModTools = Project.parent_path() / "Intermediate/ModTools";
	const auto Variant = TargetVariant(Target);
	const auto Generated = ModTools / "ModHeaderTool/Generated" / Variant;
	const auto Name = Path::PathToUtf8(Project.stem());
	if (!fs::is_regular_file(Path::FileSystemPath(Generated / "Diagnostics/HookSources.json")))
	{
		return;
	}
	const auto Sources = ReadHookSources(Generated, Name, Target);
	if (Sources.Sources.empty())
	{
		return;
	}
	const auto Responses = ModTools / "HookBuild" / Variant / "NativeResponses";
	const BuildLock Lock(Responses);
	fs::create_directories(Path::FileSystemPath(Responses));
	const auto Objects = UEHookActions::ReplaceCompileSources(Graph.at("Actions"), Sources.Sources, Responses);
	for (const auto& Source : Sources.Sources)
	{
		if (!Objects.contains(Source.first))
		{
			throw std::runtime_error(Path::PathToUtf8(Source.first) +
			                         ": automatic Hook requires a native compile action for this source.");
		}
	}
	if (ReadHookSources(Generated, Name, Target) != Sources)
	{
		throw std::runtime_error("Automatic Hook inputs changed while UBT prepared its compile actions.");
	}
	File::WriteFileAtomically(Actions, Graph.dump(2) + '\n');
}

Json UEHookBuild::VerifyGameRuntime(const UEHookTarget& Target, const std::string& Module)
{
	UBTTarget UBT(Target);
	const BuildLock Lock(UBT.Work / ".build", ".lock");
	const auto Graph = UBT.ReadTargetGraph(UBT.Work / "RuntimeGraph.json", "query SDK Runtime binary ownership");
	const auto ReceiptPath = UEInvocation::Receipt(UBT.Project, Target);
	const auto Receipt = ContextDocument::ReadJson(ReceiptPath);
	if (Receipt.at("TargetType") != "Game")
	{
		throw std::runtime_error("SDK Runtime verification requires the UE Game receipt.");
	}
	// UBT ran a new target query since finalization. A valid receipt alone
	// does not prove that the same executable still occupies its path.
	const auto Link = ContextDocument::ReadJson(UBT.HostTarget / "host-link.json");
	ContextDocument::RequireFormat(Link, "UMF.UbtHostLinkReceipt");
	const auto& Recorded = Link.at("ueTargetReceipt");
	const auto Current = fs::canonical(Path::FileSystemPath(ReceiptPath));
	if (Link.at("target") != Target.Target || Link.at("platform") != Target.Platform ||
	    Link.at("architecture") != Target.Architecture || Link.at("configuration") != Target.Configuration ||
	    !Path::SamePath(Path::PathFromUtf8(ContextDocument::Text(Recorded, "path")), Current) ||
	    Recorded.at("contentHash") != Hash::HashFile(Current))
	{
		throw std::runtime_error("The Runtime image belongs to another UE target build.");
	}
	for (const auto& Binary : Graph.at("Binaries"))
	{
		const auto& Owners = Binary.at("Modules");
		if (std::find(Owners.begin(), Owners.end(), Module) == Owners.end())
		{
			continue;
		}
		const auto File = Path::ResolvePath({}, ContextDocument::Text(Binary, "File"));
		const auto Image = BinaryInspector::LaunchImage(File, Target.Platform);
		for (const auto& Product : Receipt.at("BuildProducts"))
		{
			const auto Kind = ContextDocument::Text(Product, "Type");
			if (Kind != "Executable" && Kind != "DynamicLibrary")
			{
				continue;
			}
			const auto PathName = ContextDocument::Text(Product, "Path");
			const auto ProductFile = UETargetReceipt::UEProductPath(UBT.Project.parent_path(), PathName);
			if (ProductFile.empty() ||
			    !Path::SamePath(BinaryInspector::LaunchImage(ProductFile, Target.Platform), Image))
			{
				continue;
			}
			const auto HashValue = Hash::HashFile(Image);
			std::string Witness;
			if (Link.contains("hostContentDigest"))
			{
				const auto Digest = ContextDocument::Text(Link, "hostContentDigest");
				Hash::RequireDigest(Digest, "hostContentDigest");
				Witness = "UMF_ContentContract_" + Digest;
				const auto& Proof = Link.at("contentBinary");
				const auto ProvedPath = Path::PathFromUtf8(ContextDocument::Text(Proof, "path"));
				if (Proof.at("kind") != Kind || !Path::SamePath(ProvedPath, Image) ||
				    Proof.at("contentHash") != HashValue || Proof.at("linkWitness") != Witness)
				{
					throw std::runtime_error("The SDK Runtime no longer matches its verified loader image.");
				}
			}
			BinaryInspector::ValidateHostBinary(Image, Target.Platform, Target.Architecture, Kind, Witness);
			return {{"module", Module},
			        {"project", Path::PathToUtf8(UBT.Project)},
			        {"linkReceipt", Path::PathToUtf8(UBT.HostTarget / "host-link.json")},
			        {"image", Path::PathToUtf8(Image.filename())},
			        {"kind", Kind},
			        {"imageSha256", HashValue},
			        {"link", Link}};
		}
	}
	throw std::runtime_error("The UBT Game target receipt does not own SDK Runtime module " + Module + ".");
}
} // namespace Mod::BuildTool
