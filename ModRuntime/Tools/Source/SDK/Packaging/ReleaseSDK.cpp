// Copyright (c) 2026 Nelaric Contributors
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

// UAT stages cooked data separately from the native image on mobile. Bind the
// pre-package resource to the actual UBT product, before signing or stripping.
void RequireMobileLink(const Json& Manifest, const Json& Link, const Json& Target, const fs::path& Project,
                       const fs::path& Receipt, const std::string& Backend)
{
	const auto Platform = JsonDocument::Text(Link, "platform");
	const auto Architecture = JsonDocument::Text(Link, "architecture");
	const auto& Game = Link.at("gameProject");
	const auto& SDKGame = Manifest.at("game");
	if (Link.at("ueTargetReceipt").at("contentHash") != Hash::HashFile(Receipt) ||
	    JsonDocument::Text(Link, "cookPlatform") != Tools::GameTarget::CookPlatform(Platform) ||
	    Game.at("projectName") != Path::PathToUtf8(Project.stem()) ||
	    Game.at("projectName") != SDKGame.at("projectName") || Game.at("projectId") != SDKGame.at("projectId") ||
	    Game.at("modBackends").at(Platform) != Backend || SDKGame.at("modBackends").at(Platform) != Backend)
	{
		throw std::runtime_error("Mobile Game receipt, SDK project or staged cook backend does not match.");
	}
	for (const char* Field : {"contractHash", "projectionHash", "nativeABIHash"})
	{
		if (Link.at(Field) != Manifest.at(Field))
		{
			throw std::runtime_error(std::string("The mobile Game and SDK have different ") + Field + ".");
		}
	}
	fs::path Image;
	for (const auto& Product : Target.at("BuildProducts"))
	{
		const auto File = JsonDocument::Text(Product, "Path");
		if (Tools::GameTarget::IsMobileImage(Platform, Architecture, File, JsonDocument::Text(Product, "Type"),
		                                     Target.value("Launch", "")))
		{
			if (!Image.empty())
			{
				throw std::runtime_error("Multiple native Game images for the requested mobile architecture.");
			}
			constexpr std::string_view Prefix = "$(ProjectDir)/";
			Image = Path::ResolveGeneratedPath(Project.parent_path(), std::string_view(File).substr(Prefix.size()));
		}
	}
	if (Image.empty())
	{
		throw std::runtime_error("Mobile publication requires the original native UBT Game image for this ABI.");
	}
	const auto Digest = Hash::HashFile(Image);
	const auto Generation = JsonDocument::Text(Link, "generationId");
	Hash::RequireDigest(Generation, "generationId");
	const auto* Kind = Platform == "Android" ? "DynamicLibrary" : "Executable";
	if (Link.contains("hostContentDigest"))
	{
		const auto Content = JsonDocument::Text(Link, "hostContentDigest");
		Hash::RequireDigest(Content, "hostContentDigest");
		BinaryInspector::ValidateHostBinary(Image, Platform, Architecture, Kind, "UMF_ContentContract_" + Content);
	}
	for (const auto& Owner : Link.at("binaries"))
	{
		const auto Witness = "UMF_HostBinding_" + JsonDocument::Text(Owner, "ownerModule") + "_" + Generation;
		if (Owner.at("kind") != Kind || Owner.at("contentHash") != Digest || Owner.at("linkWitness") != Witness ||
		    !Path::SamePath(Path::PathFromUtf8(JsonDocument::Text(Owner, "path")), Image))
		{
			throw std::runtime_error("Stale or mismatched mobile host binding evidence.");
		}
		BinaryInspector::ValidateHostBinary(Image, Platform, Architecture, Kind, Witness);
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
	const auto TargetPlatform = JsonDocument::Text(Target, "Platform");
	const auto TargetArchitecture = JsonDocument::Text(Link, "architecture");
	const bool bMobile = Tools::GameTarget::IsMobile(TargetPlatform);
	const auto Configuration = JsonDocument::Text(Target, "Configuration");
	const auto& Owners = Link.at("binaries");
	if (Target.at("TargetType") != "Game" || !Owners.is_array() || Owners.empty() ||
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
	fs::path Executable;
	if (bMobile)
	{
		RequireMobileLink(Manifest, Link, Target, Project, ReceiptPath, Backend);
	}
	else
	{
		for (const auto& Owner : Owners)
		{
			const auto Image = Path::PathFromUtf8(JsonDocument::Text(Owner, "path"));
			const auto Relative = Image.lexically_relative(Project.parent_path());
			auto StagedImage = Path::ResolveGeneratedPath(Stage, Path::PathToUtf8(Relative));
			if (Owner.at("kind") == "Executable")
			{
				// Modern Mac stages put game content under Contents/UE and the process under Contents/MacOS.
				if (TargetPlatform == "Mac" && Stage.parent_path().filename() == "UE" &&
				    Stage.parent_path().parent_path().filename() == "Contents")
				{
					StagedImage = Stage.parent_path().parent_path() / "MacOS" / Image.filename();
				}
				if (!Executable.empty() && Executable != StagedImage)
				{
					throw std::runtime_error("More than one Game executable in the link receipt.");
				}
				Executable = StagedImage;
			}
			if (!fs::is_regular_file(Path::FileSystemPath(StagedImage)))
			{
				throw std::runtime_error("Missing staged Game image: " + Path::PathToUtf8(Relative));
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
	const auto Contract = Bundle / "Contract" / "SDKContract.json";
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
	if (Manifest.contains("hostContentDigest") || Link.contains("hostContentDigest") ||
	    Manifest.contains("hostContentSha256"))
	{
		const auto Digest = JsonDocument::Text(Manifest, "hostContentDigest");
		if (JsonDocument::Text(Link, "hostContentDigest") != Digest)
		{
			throw std::runtime_error("Game and SDK host content contracts do not match.");
		}
		ReleaseInfo["hostContentDigest"] = Digest;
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
	// Earlier interface-only bundles omit both program and content fields.
	// An old native authoring ABI cannot be republished as a WASM toolchain.
	const auto SDKContract = JsonDocument::ReadJson(Contract);
	JsonDocument::RequireFormat(SDKContract, "UMF.SdkContract");
	const bool bHasProgram = Manifest.contains("wasmProgram") && !Manifest.at("wasmProgram").is_null();
	if (SDKContract.contains("hostContentDigest") != Manifest.contains("hostContentDigest") ||
	    (SDKContract.contains("hostContentDigest") &&
	     SDKContract.at("hostContentDigest") != Manifest.at("hostContentDigest")))
	{
		throw std::runtime_error("The published host content identity differs from the SDK contract.");
	}
	if (SDKContract.contains("nativeAuthoringVersion") != bHasProgram ||
	    Manifest.at("capabilities").value("wasmSdkGenerated", false) != bHasProgram ||
	    (!Manifest.contains("wasmProgram") &&
	     (SDKContract.contains("hostContentDigest") || SDKContract.contains("wasm"))) ||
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
		StageAuthorToolchains(Project.parent_path(), Author);
	}
	StageFiles::CopyFile(Contract, SDK / "SDKContract.json");
	File::WriteFileAtomically(SDK / "GameRelease.json", Bytes);
	File::WriteFileAtomically(Sidecar, Bytes);
	fs::rename(Path::FileSystemPath(SDK), Path::FileSystemPath(Destination));
	return {
	    {"release", ReleaseInfo}, {"stageMetadata", Path::PathToUtf8(Sidecar)}, {"sdk", Path::PathToUtf8(Destination)}};
}
} // namespace Mod::SDKTool
