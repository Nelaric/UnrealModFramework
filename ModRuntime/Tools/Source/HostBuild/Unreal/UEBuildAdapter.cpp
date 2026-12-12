// Copyright (c) 2026 Nelaric Contributors
/** @file UEBuildAdapter.cpp
 * @brief Binds a host generation to its UBT target and native images.
 */
#include "UEBuildAdapter.h"

#include "Contracts/ArtifactProtocol.h"
#include "Execution/WorkflowPlan.h"
#include "Host/Files/BuildLock.h"
#include "Host/Files/Executable.h"
#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "Host/Files/TemporaryName.h"
#include "Common/Hash/Hash.h"
#include "Target/Binary/BinaryInspector.h"
#include "Target/GameTarget.h"
#include "Common/Files/WatchedFiles.h"
#include "HostBuild/ArchiveBuild/ContextDocument.h"
#include "HostBuild/Unreal/UETargetReceipt.h"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace
{
fs::path ChangedWatchedDirectory(const Json& Directories)
{
	for (const Json& Watch : Directories)
	{
		const auto Kind = ContextDocument::Text(Watch, "kind");
		const fs::path Root = Path::PathFromUtf8(ContextDocument::Text(Watch, "root"));
		if (!Root.is_absolute())
		{
			throw std::runtime_error("Watched directory roots must be absolute.");
		}
		if (Kind != "Source" && Kind != "Config")
		{
			throw std::runtime_error("Unsupported watched directory kind: " + Kind);
		}
		const bool bSource = Kind == "Source";
		if (bSource && !fs::is_directory(Root))
		{
			return Root;
		}
		const auto FilesNow =
		    bSource ? Tools::WatchedFiles::CollectSourceFiles({Root}) : Tools::WatchedFiles::CollectConfigFiles(Root);
		std::set<std::string> Current;
		for (const auto& Path : FilesNow)
		{
			Current.insert(Path::PathToUtf8(Path));
		}
		if (Watch.at("files") != Json(Current))
		{
			return Root;
		}
	}
	return {};
}

Json FinalizeDirectHost(const Json& Batch, const Json& Target, const fs::path& Project, const fs::path& Engine,
                        const fs::path& Receipt, const std::string& ReceiptHash, const fs::path& Output)
{
	const auto Platform = ContextDocument::Text(Batch, "platform");
	const auto Architecture = ContextDocument::Text(Batch, "architecture");
	const bool bMobile = Tools::GameTarget::IsMobile(Platform);
	const bool bContent = Batch.contains("hostContentDigest");
	const auto ReceiptArch = ContextDocument::Text(Target, "Architecture");
	// Legacy hook receipts have neither a target type nor a content identity.
	// Inspect their native image without admitting it as a portable game.
	const bool bLegacy = !Target.contains("TargetType") && !bContent &&
	                     Tools::GameTarget::IsNativeHookImage(Platform, Architecture) && ReceiptArch == Architecture;
	if (Batch.at("status") != "Complete" || Batch.at("unresolvedTypeCount") != 0 ||
	    Batch.at("target") != Target.at("TargetName") || Batch.at("platform") != Target.at("Platform") ||
	    Batch.at("configuration") != Target.at("Configuration") ||
	    (!bLegacy &&
	     !Tools::GameTarget::MatchesHostReceipt(Platform, Architecture, ReceiptArch, Target.value("TargetType", ""))))
	{
		throw std::runtime_error("The UBT receipt does not match the completed generation.");
	}
	const std::string Generation = ContextDocument::Text(Batch, "generationId");
	Hash::RequireDigest(Generation, "generationId");
	const auto ProductPath = [&](const std::string& Value) -> fs::path
	{
		constexpr std::string_view Prefix = "$(EngineDir)/";
		if (Value.starts_with(Prefix) && !Engine.empty())
		{
			return Path::ResolvePath(Engine, std::string_view(Value).substr(Prefix.size()));
		}
		return UETargetReceipt::UEProductPath(Project.parent_path(), Value);
	};
	if (!Batch.at("compilationUnits").is_array())
	{
		throw std::runtime_error("Missing host compilation units.");
	}
	std::set<std::string> Owners;
	for (const auto& Unit : Batch.at("compilationUnits"))
	{
		if (Unit.at("role") == "HostBinding")
		{
			const auto Owner = ContextDocument::Text(Unit, "ownerModule");
			ContextDocument::RequireSymbol(Owner);
			Owners.insert(Owner);
		}
	}
	std::map<fs::path, std::string> Products;
	std::map<std::string, fs::path> Modules;
	fs::path MobileImage;
	Json Game;
	const auto Descriptor = Output.parent_path() / "Target.json";
	// A standalone legacy watch may have no descriptor. Compare the
	// declared type and link model whenever UBT supplied them.
	bool bModular = Target.value("TargetType", "") == "Editor";
	if (bMobile || (bContent && fs::is_regular_file(Path::FileSystemPath(Descriptor))))
	{
		const auto Rules = ContextDocument::ReadJson(Descriptor);
		const auto& Variant = Rules.at("target");
		const auto LinkType = ContextDocument::Text(Variant, "linkType");
		bModular = LinkType == "Modular";
		if ((!bModular && LinkType != "Monolithic") || (bMobile && bModular) ||
		    Variant.at("type") != Target.at("TargetType") || Variant.at("name") != Batch.at("target") ||
		    Variant.at("platform") != Platform || Variant.at("architecture") != Architecture ||
		    Variant.at("configuration") != Batch.at("configuration"))
		{
			throw std::runtime_error("The UBT target descriptor does not match the completed generation.");
		}
		Game = Rules.at("game");
		if (bMobile && Owners.empty() && !bContent)
		{
			// Legacy mobile builds with neither API nor content bindings
			// carry no evidence that could qualify them for publication.
			Json Result = {{"status", "NoHostBindings"}, {"generationId", Generation}, {"binaries", Json::array()}};
			File::WriteFileAtomically(Output, Result.dump(2) + '\n');
			return Result;
		}
	}
	const auto BuildId = Target.at("Version").value("BuildId", "");
	for (const auto& Item : Target.at("BuildProducts"))
	{
		const auto Product = ContextDocument::Text(Item, "Path");
		const auto File = ProductPath(Product);
		if (File.empty())
		{
			continue;
		}
		const auto Kind = ContextDocument::Text(Item, "Type");
		if (bMobile)
		{
			if (Tools::GameTarget::IsMobileImage(Platform, Architecture, Product, Kind, Target.value("Launch", "")))
			{
				if (!MobileImage.empty() || !Path::IsInside(File, Project.parent_path() / "Binaries" / Platform))
				{
					throw std::runtime_error("Ambiguous or invalid mobile Game build product.");
				}
				MobileImage = BinaryInspector::LaunchImage(File, Platform);
				Products.emplace(MobileImage, Platform == "Android" ? "DynamicLibrary" : "Executable");
			}
			continue;
		}
		const auto ImageFile = Kind == "Executable" ? BinaryInspector::LaunchImage(File, Platform) : File;
		const auto [Existing, Inserted] = Products.emplace(ImageFile, Kind);
		if (!Inserted && Existing->second != Kind)
		{
			throw std::runtime_error("Conflicting types for the same UBT build product.");
		}
		if (Kind == "RequiredResource" && File.extension() == ".modules")
		{
			const auto Map = ContextDocument::ReadJson(File);
			for (const auto& [Name, Image] : Map.at("Modules").items())
			{
				if (Owners.contains(Name) || (Name == "ModLoader" && bContent))
				{
					const auto Path = Path::ResolvePath(File.parent_path(), Image.get<std::string>());
					if ((!BuildId.empty() && Map.at("BuildId") != BuildId) || !Modules.emplace(Name, Path).second)
					{
						throw std::runtime_error("Ambiguous or stale UBT module manifest for " + Name);
					}
				}
			}
		}
	}
	// Several API owners and the loader can share one monolithic
	// executable. Record the digest once for all its required symbols.
	struct ImageEvidence
	{
		std::string Kind;
		std::vector<std::string> Owners;
		std::string ContentWitness;
	};
	std::map<fs::path, ImageEvidence> Images;
	const auto Locate = [&](const std::string& Owner) -> ImageEvidence&
	{
		const bool Modular = Modules.contains(Owner);
		if (bContent && Modular != bModular)
		{
			throw std::runtime_error("The UBT module ownership does not match the link model for " + Owner);
		}
		const fs::path Image =
		    bMobile   ? MobileImage
		    : Modular ? Modules.at(Owner)
		              : BinaryInspector::LaunchImage(ProductPath(ContextDocument::Text(Target, "Launch")), Platform);
		const std::string Kind = Modular || Platform == "Android" ? "DynamicLibrary" : "Executable";
		if (!Products.contains(Image) || Products.at(Image) != Kind ||
		    (bContent && !Modular && !Path::IsInside(Image, Project.parent_path() / "Binaries" / Platform)))
		{
			throw std::runtime_error("The UBT products do not identify the owning image for " + Owner);
		}
		auto& Evidence = Images[Image];
		Evidence.Kind = Kind;
		return Evidence;
	};
	for (const auto& Owner : Owners)
	{
		Locate(Owner).Owners.push_back(Owner);
	}
	if (bContent)
	{
		const auto Digest = ContextDocument::Text(Batch, "hostContentDigest");
		Hash::RequireDigest(Digest, "hostContentDigest");
		Locate("ModLoader").ContentWitness = "UMF_ContentContract_" + Digest;
	}
	std::vector<decltype(Images)::const_iterator> ProductsToVerify;
	for (auto Image = Images.cbegin(); Image != Images.cend(); ++Image)
	{
		ProductsToVerify.push_back(Image);
	}
	auto Checked = Tools::CollectTasks(ProductsToVerify.size(), Tools::TaskResource::CPU,
	                                   [&](std::size_t Index)
	                                   {
		                                   const auto& [Image, Evidence] = *ProductsToVerify[Index];
		                                   const auto Digest = Hash::HashFile(Image);
		                                   const auto Prove = [&](const std::string& Witness) -> Json
		                                   {
			                                   BinaryInspector::ValidateHostBinary(Image, Platform, Architecture,
			                                                                       Evidence.Kind, Witness);
			                                   return {{"path", Path::PathToUtf8(Image)},
			                                           {"kind", Evidence.Kind},
			                                           {"contentHash", Digest},
			                                           {"linkWitness", Witness}};
		                                   };
		                                   std::vector<Json> Records;
		                                   for (const auto& Owner : Evidence.Owners)
		                                   {
			                                   auto Binding = Prove("UMF_HostBinding_" + Owner + "_" + Generation);
			                                   Binding["ownerModule"] = Owner;
			                                   Records.push_back(std::move(Binding));
		                                   }
		                                   if (!Evidence.ContentWitness.empty())
		                                   {
			                                   Records.push_back(Prove(Evidence.ContentWitness));
		                                   }
		                                   return Records;
	                                   });
	std::map<std::string, Json> Sorted;
	Json ContentBinary;
	for (auto& Records : Checked)
	{
		for (auto& Record : Records)
		{
			if (Record.contains("ownerModule"))
			{
				const auto Owner = ContextDocument::Text(Record, "ownerModule");
				Sorted.emplace(Owner, std::move(Record));
			}
			else
			{
				ContentBinary = std::move(Record);
			}
		}
	}
	Json Binaries = Json::array();
	for (auto& [Owner, Record] : Sorted)
	{
		Binaries.push_back(std::move(Record));
	}
	Json Record = {{"format", "UMF.UbtHostLinkReceipt"},
	               {"schemaVersion", 0},
	               {"generationId", Generation},
	               {"ueTargetReceipt", {{"path", Path::PathToUtf8(Receipt)}, {"contentHash", ReceiptHash}}},
	               {"binaries", Binaries}};
	for (const auto Field :
	     {"target", "platform", "architecture", "configuration", "contractHash", "projectionHash", "nativeABIHash"})
	{
		Record[Field] = Batch.at(Field);
	}
	if (bContent)
	{
		// This proof is independent of the API list. An asset-only game
		// must prove its loader even when no HostBinding units exist.
		Record["hostContentDigest"] = Batch.at("hostContentDigest");
		Record["contentBinary"] = std::move(ContentBinary);
	}
	if (!Game.is_null())
	{
		Record["gameProject"] = Game;
		Record["cookPlatform"] = Tools::GameTarget::CookPlatform(Platform);
	}
	File::WriteFileAtomically(Output, Record.dump(2) + '\n');
	return Record;
}
} // namespace

void UEBuildAdapter::RefreshUEWatches(const fs::path& ContextSetPath)
{
	if (!fs::is_regular_file(ContextSetPath))
	{
		return;
	}
	const fs::path ContextSet = fs::canonical(Path::FileSystemPath(ContextSetPath));
	const Json Pipeline = Json::parse(File::ReadFile(ContextSet), nullptr, false);
	if (!Pipeline.is_object())
	{
		return;
	}
	if (Pipeline.value("format", "") != "UMF.ModHostContextSet" || !Pipeline.contains("schemaVersion") ||
	    !Pipeline.at("schemaVersion").is_number_integer() || Pipeline.at("schemaVersion") != 0)
	{
		return;
	}
	const fs::path Manifest =
	    Path::ResolvePath(ContextSet.parent_path(), ContextDocument::Text(Pipeline, "generatedManifest"));
	if (!fs::is_regular_file(Manifest))
	{
		return;
	}
	const Json Batch = Json::parse(File::ReadFile(Manifest), nullptr, false);
	if (!Batch.is_object() || Batch.value("format", "") != Tools::ArtifactProtocol::GeneratedArtifacts.Name ||
	    !Batch.contains("schemaVersion") || !Batch.at("schemaVersion").is_number_integer() ||
	    Batch.at("schemaVersion") != Tools::ArtifactProtocol::GeneratedArtifacts.Version ||
	    Batch.value("status", "") != "Complete" || !Batch.contains("watchedDirectories") ||
	    !Batch.contains("inputFiles"))
	{
		return;
	}
	fs::path Changed;
	// The tool shipped in a replacement plugin may be older than the
	// project's last UHT run. Invalidate the previous export even when
	// the source inventory and its timestamps did not change.
	if (Batch.contains("hostContentDigest") || Pipeline.contains("generatorSha256"))
	{
		const fs::path Tool = Executable::ExecutablePath();
		if (!Pipeline.contains("generatorSha256") || Pipeline.at("generatorSha256") != Hash::HashFile(Tool))
		{
			Changed = Tool;
		}
	}
	if (Changed.empty())
	{
		Changed = ChangedWatchedDirectory(Batch.at("watchedDirectories"));
	}
	if (Changed.empty())
	{
		// Edits in registered modules can add generated UHT compile actions to the owning binary.
		std::set<std::string> Sources;
		for (const auto& Watch : Batch.at("watchedDirectories"))
		{
			if (Watch.at("kind") == "Source")
			{
				for (const auto& File : Watch.at("files"))
				{
					Sources.insert(File.get<std::string>());
				}
			}
		}
		const auto GeneratedTime = fs::last_write_time(Manifest);
		for (const auto& File : Batch.at("inputFiles"))
		{
			const auto Name = ContextDocument::Text(File, "path");
			const auto Input = Path::PathFromUtf8(Name);
			const auto& Hash = File.at("contentHash").get_ref<const std::string&>();
			if (fs::is_regular_file(Input) != !Hash.empty() ||
			    (Sources.contains(Name) && !Hash.empty() && fs::last_write_time(Input) > GeneratedTime &&
			     Mod::BuildTool::Hash::HashFile(Input) != Hash))
			{
				Changed = Input;
				break;
			}
		}
	}
	if (!Changed.empty())
	{
		File::WriteFileAtomically(ContextSet.parent_path() / ".mht-watch.stamp", TemporaryName::UniqueSuffix() + '\n');
		std::cerr << "ModTool build: generation watch changed: " << Path::PathToUtf8(Changed) << '\n';
	}
}

Json UEBuildAdapter::FinalizeUETarget(const fs::path& ContextSetPath, const fs::path& TargetReceiptPath)
{
	const fs::path ContextSet = fs::canonical(Path::FileSystemPath(ContextSetPath));
	const Json Pipeline = ContextDocument::ReadJson(ContextSet);
	ContextDocument::RequireFormat(Pipeline, "UMF.ModHostContextSet");
	const fs::path Manifest =
	    Path::ResolvePath(ContextSet.parent_path(), ContextDocument::Text(Pipeline, "generatedManifest"));
	const fs::path Project = Path::ResolvePath(ContextSet.parent_path(), ContextDocument::Text(Pipeline, "project"));
	const fs::path UBTReceipt = fs::canonical(Path::FileSystemPath(TargetReceiptPath));
	const std::string UBTBytes = File::ReadFile(UBTReceipt);
	const Json Target = Json::parse(UBTBytes);
	if (Path::ResolvePath(UBTReceipt.parent_path(), ContextDocument::Text(Target, "Project")) != Project)
	{
		throw std::runtime_error("UBT target receipt belongs to a different project.");
	}
	const BuildLock Generation(Manifest.parent_path() / ".mht.lock", "");
	const auto Batch = ContextDocument::ReadJson(Manifest);
	ContextDocument::RequireFormat(Batch, Tools::ArtifactProtocol::GeneratedArtifacts.Name,
	                               Tools::ArtifactProtocol::GeneratedArtifacts.Version);
	if (Batch.at("purpose") != "Host")
	{
		throw std::runtime_error("SDK-only generation cannot verify a linked host target.");
	}
	const auto Engine = Path::ResolvePath(ContextSet.parent_path(), ContextDocument::Text(Pipeline, "engineDirectory"));
	return FinalizeDirectHost(Batch, Target, Project, Engine, UBTReceipt, Hash::HashBytes(UBTBytes),
	                          ContextSet.parent_path() / "host-link.json");
}
} // namespace Mod::BuildTool
