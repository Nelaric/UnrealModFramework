// Copyright (c) 2026 Nelaric Contributors
/** @file ReleaseSDK.cpp
 * @brief Rechecks the linked game and stage before releasing its SDK.
 */
#include "ReleaseSDK.h"

#include "Host/Files/BuildLock.h"
#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "Common/Hash/Hash.h"
#include "SDK/Bundle/SDKBundle.h"
#include "SDK/Editor/AuthorToolchains.h"
#include "SDK/Editor/PluginSources.h"
#include "Target/Binary/BinaryInspector.h"
#include "Target/GameTarget.h"
#include "Unreal/UnrealHost.h"
#include "SDK/Packaging/StageFiles.h"
#include "SDK/Packaging/Workspace.h"
#include "SDK/Manifest/JsonDocument.h"
#include "SDK/Manifest/PortableNames.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace Mod::SDKTool
{
using namespace Mod::BuildTool;
namespace
{
bool HasAssetRegistryHeader(const fs::path& Registry)
{
	// FAssetRegistryVersion::GUID is written before the version by UE.
	constexpr std::array<unsigned char, 16> VersionGuid{0xE7, 0x9E, 0x7F, 0x71, 0x3A, 0x49, 0xB0, 0xE9,
	                                                    0x32, 0x91, 0xB3, 0x88, 0x07, 0x81, 0x38, 0x1B};
	std::array<unsigned char, VersionGuid.size()> Header{};
	std::ifstream Stream(Path::FileSystemPath(Registry), std::ios::binary);
	Stream.read(reinterpret_cast<char*>(Header.data()), static_cast<std::streamsize>(Header.size()));
	return Stream && Header == VersionGuid;
}

std::string ReadBackend(const fs::path& Paks)
{
	bool bPak = false;
	bool bStore = false;
	for (const auto& Entry : fs::directory_iterator(Path::FileSystemPath(Paks)))
	{
		if (!Entry.is_regular_file())
		{
			continue;
		}
		if (Entry.path().extension() == ".utoc")
		{
			auto Data = Entry.path();
			Data.replace_extension(".ucas");
			if (!fs::is_regular_file(Data) || !fs::file_size(Entry.path()) || !fs::file_size(Data))
			{
				throw std::runtime_error("The stage contains an incomplete IoStore container.");
			}
			bStore = true;
		}
		bPak |= Entry.path().extension() == ".pak" && fs::file_size(Entry.path()) > 0;
	}
	if (!bStore && !bPak)
	{
		throw std::runtime_error("No cooked Pak or IoStore containers were found in the staged game.");
	}
	return bStore ? "IoStore" : "Pak";
}

// A release can be assembled long after the build. Bind the selected
// product to the original project and receipt before opening any image.
fs::path GameImage(const Json& Target, const fs::path& Project, const std::string& Architecture)
{
	const auto Platform = JsonDocument::Text(Target, "Platform");
	const bool Mobile = Tools::GameTarget::IsMobile(Platform);
	const auto Launch = Target.value("Launch", "");
	constexpr std::string_view Prefix = "$(ProjectDir)/";
	fs::path Image;
	for (const auto& Product : Target.at("BuildProducts"))
	{
		const auto File = JsonDocument::Text(Product, "Path");
		const auto Kind = JsonDocument::Text(Product, "Type");
		const bool Match = Mobile ? Tools::GameTarget::IsMobileImage(Platform, Architecture, File, Kind, Launch)
		                          : File == Launch && Kind == "Executable" && File.starts_with(Prefix);
		if (!Match)
		{
			continue;
		}
		if (!Image.empty())
		{
			throw std::runtime_error("Ambiguous native Game image in the UBT receipt.");
		}
		const auto PathInProject = std::string_view(File).substr(Prefix.size());
		const auto ProductPath = Path::ResolveGeneratedPath(Project.parent_path(), PathInProject);
		Image = BinaryInspector::LaunchImage(ProductPath, Platform);
	}
	if (Image.empty() || !Path::IsInside(Image, Project.parent_path() / "Binaries" / Platform))
	{
		throw std::runtime_error("Publication requires the original native UBT Game image for this target.");
	}
	return Image;
}

fs::path StagedImage(const fs::path& Project, const fs::path& Stage, const fs::path& Image, std::string_view Platform)
{
	// Mac places project content under Contents/UE and the image in MacOS.
	const auto Contents = Stage.parent_path().parent_path();
	const auto Relative = Image.lexically_relative(Project.parent_path());
	const auto File = Platform == "Mac" && Stage.parent_path().filename() == "UE" && Contents.filename() == "Contents"
	                      ? Path::ResolveGeneratedPath(Contents, "MacOS/" + Path::PathToUtf8(Image.filename()))
	                      : Path::ResolveGeneratedPath(Stage, Path::PathToUtf8(Relative));
	if (!fs::is_regular_file(Path::FileSystemPath(File)))
	{
		throw std::runtime_error("Missing staged Game image: " + Path::PathToUtf8(File));
	}
	return File;
}

// The registered owners include modules that only supply a connection
// endpoint. Derive the set from the SDK instead of trusting a receipt with
// a missing row or a duplicate owner.
std::set<std::string> BindingOwners(const fs::path& Bundle, const Json& Manifest, const Json& Contract)
{
	const auto Relative = JsonDocument::Text(Contract, "connectionDescriptor");
	const auto File = Path::ResolveGeneratedPath(Bundle, Relative);
	const auto& Files = Manifest.at("files");
	const auto Entry =
	    std::find_if(Files.begin(), Files.end(), [&](const Json& Item) { return Item.at("path") == Relative; });
	if (Entry == Files.end() || Entry->at("contentHash") != Hash::HashFile(File))
	{
		throw std::runtime_error("Missing or stale SDK connection descriptor.");
	}
	const auto Descriptor = JsonDocument::ReadJson(File);
	std::set<std::string> Owners;
	for (const auto& Connection : Descriptor.at("connections"))
	{
		Owners.insert(JsonDocument::Text(Connection, "ownerModule"));
	}
	for (const auto& API : Descriptor.at("apis"))
	{
		Owners.insert(JsonDocument::Text(API, "ownerModule"));
	}
	return Owners;
}

void RequireGameLink(const Json& Manifest, const Json& Contract, const Json& Link, const fs::path& Project,
                     const std::string& Backend)
{
	const auto Platform = JsonDocument::Text(Link, "platform");
	const auto& Game = Link.at("gameProject");
	const auto& SDKGame = Manifest.at("game");
	if (JsonDocument::Text(Link, "cookPlatform") != Tools::GameTarget::CookPlatform(Platform) ||
	    Game.at("projectName") != Path::PathToUtf8(Project.stem()) ||
	    Game.at("projectName") != SDKGame.at("projectName") || Game.at("projectId") != SDKGame.at("projectId") ||
	    Game.at("modBackends").at(Platform) != Backend || SDKGame.at("modBackends").at(Platform) != Backend)
	{
		throw std::runtime_error("Game receipt, SDK project or staged cook backend does not match.");
	}
	for (const char* Field : {"contractHash", "projectionHash", "nativeABIHash"})
	{
		Hash::RequireDigest(JsonDocument::Text(Link, Field), Field);
		if (Link.at(Field) != Manifest.at(Field) || Contract.at(Field) != Manifest.at(Field))
		{
			throw std::runtime_error(std::string("The Game and SDK have different ") + Field + ".");
		}
	}
}

void RequireGameSymbols(const Json& Link, const fs::path& Image, const fs::path& Staged, std::set<std::string> Expected)
{
	const auto Platform = JsonDocument::Text(Link, "platform");
	const auto Architecture = JsonDocument::Text(Link, "architecture");
	const auto Digest = Hash::HashFile(Image);
	const auto Generation = JsonDocument::Text(Link, "generationId");
	Hash::RequireDigest(Generation, "generationId");
	const auto* Kind = Platform == "Android" ? "DynamicLibrary" : "Executable";
	// Mobile UAT packages and signs the image after release staging.
	// Desktop staging may already have signed it or stripped symbols.
	// If the bytes differ, the staged image must prove its own bindings.
	const bool RecheckStage = !Staged.empty() && Hash::HashFile(Staged) != Digest;
	const auto Require = [&](const Json& Evidence, const std::string& Witness)
	{
		const auto Recorded = Path::PathFromUtf8(JsonDocument::Text(Evidence, "path"));
		if (Evidence.at("kind") != Kind || Evidence.at("contentHash") != Digest ||
		    Evidence.at("linkWitness") != Witness || !Path::SamePath(Recorded, Image))
		{
			throw std::runtime_error("Stale or mismatched native Game binding evidence.");
		}
		BinaryInspector::ValidateHostBinary(Image, Platform, Architecture, Kind, Witness);
		if (RecheckStage)
		{
			BinaryInspector::ValidateHostBinary(Staged, Platform, Architecture, Kind, Witness);
		}
	};
	if (Link.contains("hostContentDigest"))
	{
		const auto ContentDigest = JsonDocument::Text(Link, "hostContentDigest");
		Hash::RequireDigest(ContentDigest, "hostContentDigest");
		Require(Link.at("contentBinary"), "UMF_ContentContract_" + ContentDigest);
	}
	for (const auto& Binding : Link.at("binaries"))
	{
		const auto Owner = JsonDocument::Text(Binding, "ownerModule");
		if (Link.contains("hostContentDigest") && !Expected.erase(Owner))
		{
			throw std::runtime_error("Unexpected or duplicate Game host binding for " + Owner);
		}
		Require(Binding, "UMF_HostBinding_" + Owner + "_" + Generation);
	}
	if (!Expected.empty())
	{
		throw std::runtime_error("Missing Game host binding for " + *Expected.begin());
	}
}
} // namespace

Json ReleaseSDK::Publish(const fs::path& Bundle, const fs::path& LinkFile, const fs::path& RegistryFile,
                         const fs::path& StagedProject, const fs::path& Support, const fs::path& Output)
{
	const auto Manifest = JsonDocument::ReadJson(Bundle / "Manifest.json");
	JsonDocument::RequireFormat(Manifest, "UMF.ModSdkBundle");
	const auto Link = JsonDocument::ReadJson(LinkFile);
	JsonDocument::RequireFormat(Link, "UMF.UbtHostLinkReceipt");
	const auto& Receipt = Link.at("ueTargetReceipt");
	const auto ReceiptPath = Path::PathFromUtf8(JsonDocument::Text(Receipt, "path"));
	const auto Target = JsonDocument::ReadJson(ReceiptPath);
	if (Receipt.at("contentHash") != Hash::HashFile(ReceiptPath))
	{
		throw std::runtime_error("The UBT Game receipt changed after link verification.");
	}
	const auto TargetPlatform = JsonDocument::Text(Target, "Platform");
	const auto TargetArchitecture = JsonDocument::Text(Link, "architecture");
	const bool bMobile = Tools::GameTarget::IsMobile(TargetPlatform);
	const auto Configuration = JsonDocument::Text(Target, "Configuration");
	const auto& Owners = Link.at("binaries");
	const bool bHasContent = Manifest.contains("hostContentDigest");
	if (Target.at("TargetType") != "Game" || !Owners.is_array() || (Owners.empty() && !bHasContent) ||
	    Link.contains("hostContentDigest") != bHasContent || Link.contains("contentBinary") != bHasContent ||
	    Link.at("platform") != Target.at("Platform") || Link.at("configuration") != Configuration ||
	    !Tools::GameTarget::MatchesReceipt(TargetPlatform, TargetArchitecture,
	                                       JsonDocument::Text(Target, "Architecture")) ||
	    Link.at("target") != Target.at("TargetName") || (Configuration != "Development" && Configuration != "Shipping"))
	{
		throw std::runtime_error(
		    "A verified Development or Shipping Game link receipt is required to publish a release.");
	}
	const auto SDKPlugin = JsonDocument::Text(Manifest, "pluginName");
	const auto Plugins = Target.value("BuildPlugins", Json::array());
	if (!Plugins.is_array() || std::find(Plugins.begin(), Plugins.end(), SDKPlugin) == Plugins.end())
	{
		throw std::runtime_error("The verified Game target must include the SDK Runtime plugin " + SDKPlugin + ".");
	}
	const auto Project = Path::ResolvePath(ReceiptPath.parent_path(), JsonDocument::Text(Target, "Project"));
	const auto Stage = fs::canonical(Path::FileSystemPath(StagedProject));
	if (Stage.filename() != Project.stem() &&
	    (!bMobile || Path::PathToUtf8(Stage.filename()) != PortableNames::Fold(Path::PathToUtf8(Project.stem()))))
	{
		throw std::runtime_error("The stage must point to the staged game project directory.");
	}
	const bool bLowercase = TargetPlatform == "IOS" && fs::is_directory(Stage / "content/paks");
	const auto Content = Stage / (bLowercase ? "content" : "Content");
	const auto Paks = Content / (bLowercase ? "paks" : "Paks");
	const auto Backend = ReadBackend(Paks);
	const auto Contract = Bundle / "Contract" / "SDKContract.json";
	const auto SDKContract = JsonDocument::ReadJson(Contract);
	JsonDocument::RequireFormat(SDKContract, "UMF.SdkContract");
	if (SDKContract.contains("hostContentDigest") != bHasContent ||
	    (bHasContent && (SDKContract.at("hostContentDigest") != Manifest.at("hostContentDigest") ||
	                     Link.at("hostContentDigest") != Manifest.at("hostContentDigest"))))
	{
		throw std::runtime_error("The linked Game, SDK and manifest disagree on the host content identity.");
	}
	fs::path Executable;
	if (bHasContent || bMobile)
	{
		RequireGameLink(Manifest, SDKContract, Link, Project, Backend);
		const auto Image = GameImage(Target, Project, TargetArchitecture);
		if (!bMobile)
		{
			Executable = StagedImage(Project, Stage, Image, TargetPlatform);
		}
		auto Expected = bHasContent ? BindingOwners(Bundle, Manifest, SDKContract) : std::set<std::string>{};
		RequireGameSymbols(Link, Image, Executable, std::move(Expected));
	}
	else
	{
		// Desktop receipts predating content contracts only identify the
		// executable through the owning modules.
		for (const auto& Owner : Owners)
		{
			const auto Image = Path::PathFromUtf8(JsonDocument::Text(Owner, "path"));
			const bool bExecutable = Owner.at("kind") == "Executable";
			const auto Staged = StagedImage(Project, Stage, Image, bExecutable ? TargetPlatform : "");
			if (bExecutable)
			{
				if (!Executable.empty() && Executable != Staged)
				{
					throw std::runtime_error("More than one Game executable in the link receipt.");
				}
				Executable = Staged;
			}
		}
		if (Executable.empty())
		{
			throw std::runtime_error("The Game release requires a verified monolithic executable.");
		}
	}
	const auto Registry = fs::canonical(Path::FileSystemPath(RegistryFile));
	const auto CookPlatform = Path::PathToUtf8(Registry.parent_path().filename());
	const auto ExpectedCookPlatform = Tools::GameTarget::CookPlatform(TargetPlatform);
	const auto Release = Path::PathToUtf8(Registry.parent_path().parent_path().filename());
	if (Registry.filename() != "AssetRegistry.bin" || !HasAssetRegistryHeader(Registry) ||
	    CookPlatform != ExpectedCookPlatform || Release.empty() || Release.size() > 128 ||
	    Release.find("..") != Release.npos ||
	    Release.find_first_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789") != 0 ||
	    Release.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.") !=
	        std::string::npos)
	{
		throw std::runtime_error(
		    "Supply the real Releases/<version>/<cook platform>/AssetRegistry.bin from the Game cook.");
	}
	const auto Inputs = JsonDocument::ReadJson(Support);
	const auto& Version = Target.at("Version");
	const auto Branch = Version.at("BranchName").get<std::string>();
	const auto EngineVersion = Version.at("MajorVersion").dump() + "." + Version.at("MinorVersion").dump() + "." +
	                           Version.at("PatchVersion").dump() + "-" + Version.at("Changelist").dump() +
	                           (Branch.empty() ? "" : "+" + Branch);
	Json ReleaseInfo = {{"format", "UMF.GameRelease"},
	                    {"schemaVersion", 0},
	                    {"engineVersion", EngineVersion},
	                    {"gameProjectId", JsonDocument::Text(Manifest, "gameProjectId")},
	                    {"macTeamId", bMobile ? std::string() : Inputs.value("macTeamId", std::string())},
	                    {"baseReleaseVersion", Release},
	                    {"backend", Backend},
	                    {"targetPlatform", TargetPlatform},
	                    {"targetArchitecture", TargetArchitecture},
	                    {"cookPlatform", CookPlatform},
	                    {"cookConfiguration", Configuration},
	                    {"sdkVersion", Manifest.at("sdkVersion")}};
	if (bHasContent)
	{
		ReleaseInfo["hostContentDigest"] = Manifest.at("hostContentDigest");
	}
	if (Inputs.contains("compatibility"))
	{
		ReleaseInfo["compatibility"] = Inputs.at("compatibility");
	}
	const auto ReleaseRoot = bMobile ? Content
	                         : TargetPlatform == "Mac" && Executable.parent_path().filename() == "MacOS"
	                             ? Executable.parent_path().parent_path() / "Resources"
	                             : Executable.parent_path();
	// iOS UAT lowercases resource paths.
	const auto Sidecar = ReleaseRoot / (TargetPlatform == "IOS" ? "modruntimerelease.json" : "ModRuntimeRelease.json");
	const auto Destination = fs::weakly_canonical(Path::FileSystemPath(Output));
	if (Mod::BuildTool::Path::IsInside(Destination, Bundle) || Mod::BuildTool::Path::IsInside(Destination, Stage) ||
	    Mod::BuildTool::Path::IsInside(Bundle, Destination) || Mod::BuildTool::Path::IsInside(Stage, Destination))
	{
		throw std::runtime_error("Use a separate output directory for the immutable release SDK.");
	}
	const BuildLock PublishLock(Destination);
	const BuildLock StageLock(Sidecar);
	if (fs::exists(Destination))
	{
		throw std::runtime_error("The published release SDK is immutable.");
	}
	const Workspace Incoming(Destination.parent_path());
	const auto SDK = Incoming.Root / "SDK";
	const auto PublishedRegistry = SDK / "Releases" / Release / CookPlatform / "AssetRegistry.bin";
	StageFiles::CopyTree(Registry.parent_path(), PublishedRegistry.parent_path());
	ReleaseInfo["baseRegistrySha256"] = Hash::HashFile(PublishedRegistry);
	const auto Bytes = ReleaseInfo.dump(2) + '\n';
	if (fs::exists(Sidecar) && File::ReadFile(Sidecar) != Bytes)
	{
		throw std::runtime_error("Use a fresh game stage for a different release.");
	}
	if (!Manifest.contains("authoring") || !Manifest.at("authoring").is_object())
	{
		throw std::runtime_error("Regenerate this SDK bundle with the registered authoring tools before release.");
	}
	// Versioned bundles keep the Editor and GameExport plugins separate. The
	// packager resolves resources from the plugin that owns DevelopmentEditor.
	const fs::path PluginDirectory = SDK / "Plugins";
	const fs::path Author = PluginDirectory / PluginSources::DevelopmentPluginName;
	StageFiles::CopyTree(Bundle / "Plugins", PluginDirectory);
	// Verify the copy that will actually be installed by the author.
	SDKBundle::VerifyHostContent(SDK, Manifest);
	InstallAuthorToolchains(Manifest, Project.parent_path(), Bundle, Author);
	StageFiles::CopyFile(Contract, SDK / "SDKContract.json");
	if (bHasContent && JsonDocument::ReadJson(SDK / "SDKContract.json") != SDKContract)
	{
		throw std::runtime_error("The SDK contract changed during release publication.");
	}
	File::WriteFileAtomically(SDK / "GameRelease.json", Bytes);
	File::WriteFileAtomically(Sidecar, Bytes);
	fs::rename(Path::FileSystemPath(SDK), Path::FileSystemPath(Destination));
	return {
	    {"release", ReleaseInfo}, {"stageMetadata", Path::PathToUtf8(Sidecar)}, {"sdk", Path::PathToUtf8(Destination)}};
}
} // namespace Mod::SDKTool
