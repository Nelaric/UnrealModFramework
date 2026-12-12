// Copyright (c) 2026 Nelaric Contributors
/** @file ReleaseSDK.cpp
 * @brief Rechecks the linked game and stage before releasing its SDK.
 */
#include "ReleaseSDK.h"

#include "Host/Files/BuildLock.h"
#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "Common/Hash/Hash.h"
#include "SDK/Editor/AuthorToolchains.h"
#include "SDK/Editor/PluginSources.h"
#include "Target/Binary/BinaryInspector.h"
#include "Target/GameTarget.h"
#include "Unreal/UnrealHost.h"
#include "SDK/Packaging/StageFiles.h"
#include "SDK/Packaging/Workspace.h"
#include "SDK/Manifest/JsonDocument.h"
#include "SDK/Manifest/PortableNames.h"
#include "SDK/Bundle/SDKBundle.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>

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

void RequireGameLink(const Json& Manifest, const Json& Link, const fs::path& Project, const std::string& Backend)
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
	for (const char* Field : {"contractHash", "projectionHash", "nativeABIHash", "hostContentDigest"})
	{
		Hash::RequireDigest(JsonDocument::Text(Link, Field), Field);
		if (Link.at(Field) != Manifest.at(Field))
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
	Require(Link.at("contentBinary"), "UMF_ContentContract_" + JsonDocument::Text(Link, "hostContentDigest"));
	for (const auto& Binding : Link.at("binaries"))
	{
		const auto Owner = JsonDocument::Text(Binding, "ownerModule");
		if (!Expected.erase(Owner))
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
	if (Target.at("TargetType") != "Game" || !Owners.is_array() || Owners.empty() ||
	    !Link.contains("hostContentDigest") || !Link.contains("contentBinary") ||
	    Link.at("platform") != Target.at("Platform") || Link.at("configuration") != Configuration ||
	    !Tools::GameTarget::MatchesReceipt(TargetPlatform, TargetArchitecture,
	                                       JsonDocument::Text(Target, "Architecture")) ||
	    Link.at("target") != Target.at("TargetName") || (Configuration != "Development" && Configuration != "Shipping"))
	{
		throw std::runtime_error(
		    "A verified Development or Shipping Game link receipt is required to publish a release.");
	}
	const auto SDKPlugin = JsonDocument::Text(Manifest, "pluginName");
	const auto BuildPlugins = Target.value("BuildPlugins", Json::array());
	if (!BuildPlugins.is_array() ||
	    std::find(BuildPlugins.begin(), BuildPlugins.end(), SDKPlugin) == BuildPlugins.end())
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
	RequireGameLink(Manifest, Link, Project, Backend);
	const auto Contract = Bundle / "Contract" / "SDKContract.json";
	const auto SDKContract = JsonDocument::ReadJson(Contract);
	JsonDocument::RequireFormat(SDKContract, "UMF.SdkContract");
	const auto Image = GameImage(Target, Project, TargetArchitecture);
	fs::path Executable;
	if (!bMobile)
	{
		// Modern Mac stages put content in Contents/UE and the process in Contents/MacOS.
		const auto Contents = Stage.parent_path().parent_path();
		if (TargetPlatform == "Mac" && Stage.parent_path().filename() == "UE" && Contents.filename() == "Contents")
		{
			Executable = Path::ResolveGeneratedPath(Contents, "MacOS/" + Path::PathToUtf8(Image.filename()));
		}
		else
		{
			const auto Relative = Image.lexically_relative(Project.parent_path());
			Executable = Path::ResolveGeneratedPath(Stage, Path::PathToUtf8(Relative));
		}
		if (!fs::is_regular_file(Path::FileSystemPath(Executable)))
		{
			throw std::runtime_error("Missing staged Game executable.");
		}
	}
	RequireGameSymbols(Link, Image, Executable, BindingOwners(Bundle, Manifest, SDKContract));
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
	ReleaseInfo["hostContentDigest"] = Manifest.at("hostContentDigest");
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
	// A legacy native ABI cannot be republished as a WASM toolchain.
	const bool bHasProgram = Manifest.contains("wasmProgram") && !Manifest.at("wasmProgram").is_null();
	if (SDKContract.at("hostContentDigest") != Manifest.at("hostContentDigest"))
	{
		throw std::runtime_error("The published host content identity differs from the SDK contract.");
	}
	if (SDKContract.contains("nativeAuthoringVersion") != bHasProgram ||
	    Manifest.at("capabilities").value("wasmSdkGenerated", false) != bHasProgram ||
	    !Manifest.contains("wasmProgram") ||
	    (bHasProgram &&
	     (!SDKContract.contains("wasm") || SDKContract.at("nativeAuthoringVersion") != 0 ||
	      Manifest.at("wasmProgram").at("target") != "wasm32" || SDKContract.at("wasm").at("target") != "wasm32" ||
	      Manifest.at("wasmProgram").at("abiVersion") != SDKContract.at("wasm").at("version") ||
	      Manifest.at("wasmProgram").at("module") != SDKContract.at("wasm").at("module"))))
	{
		throw std::runtime_error("Regenerate this SDK bundle with the WASM authoring toolchain before release.");
	}
	// Versioned bundles keep the Editor and GameExport plugins separate. The
	// packager resolves resources from the plugin that owns DevelopmentEditor.
	const fs::path Plugins = SDK / "Plugins";
	const fs::path Author = Plugins / PluginSources::DevelopmentPluginName;
	StageFiles::CopyTree(Bundle / "Plugins", Plugins);
	// The source bundle can change between its build and release. Verify
	// the copy the author will actually install before publishing either side.
	SDKBundle::VerifyHostContent(SDK, Manifest);
	if (bHasProgram)
	{
		const auto& Editor = Manifest.at("editor");
		if (Editor.at("platform") != Tools::UnrealHost::Platform ||
		    Editor.at("architecture") != Tools::UnrealHost::Architecture)
		{
			throw std::runtime_error("Publish the WASM author toolchain on the matching SDK Editor host.");
		}
		StageFiles::CopyTree(Bundle / "Native", Author / "Native");
		// The Editor binary in a versioned bundle already knows its
		// expected sysroot. Bundles predating the layout tag use WASI paths.
		const auto& Program = Manifest.at("wasmProgram");
		const std::string Layout = Program.contains("toolchainLayout") ? JsonDocument::Text(Program, "toolchainLayout")
		                                                               : std::string(OriginalToolchainLayout);
		StageAuthorToolchains(Project.parent_path(), Author, Layout);
	}
	StageFiles::CopyFile(Contract, SDK / "SDKContract.json");
	File::WriteFileAtomically(SDK / "GameRelease.json", Bytes);
	File::WriteFileAtomically(Sidecar, Bytes);
	fs::rename(Path::FileSystemPath(SDK), Path::FileSystemPath(Destination));
	return {
	    {"release", ReleaseInfo}, {"stageMetadata", Path::PathToUtf8(Sidecar)}, {"sdk", Path::PathToUtf8(Destination)}};
}
} // namespace Mod::SDKTool
