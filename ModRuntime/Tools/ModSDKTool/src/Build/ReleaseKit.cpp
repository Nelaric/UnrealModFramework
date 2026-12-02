// Copyright (c) 2026 Nelaric Contributors
#include "ReleaseKit.h"

#include "Common/Files/BuildLock.h"
#include "Common/Files/File.h"
#include "Common/Files/Path.h"
#include "Common/Hash/Hash.h"
#include "ModSDKTool/src/Build/PathRelations.h"
#include "ModSDKTool/src/Build/StageFiles.h"
#include "ModSDKTool/src/Build/Workspace.h"
#include "ModSDKTool/src/Bundle/SdkBundle.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace Mod::SdkTool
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

std::string ReadBackend(const fs::path& StagedProject)
{
	bool bPak = false;
	bool bStore = false;
	for (const auto& Entry : fs::directory_iterator(Path::FileSystemPath(StagedProject / "Content/Paks")))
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
} // namespace

Json ReleaseKit::Publish(const fs::path& Bundle, const fs::path& LinkFile, const fs::path& RegistryFile,
                         const fs::path& StagedProject, const fs::path& Support, const fs::path& Output)
{
	SdkBundle::InspectSdk(Bundle);
	const auto Manifest = JsonDocument::ReadJson(Bundle / "Manifest.json");
	const auto Link = JsonDocument::ReadJson(LinkFile);
	JsonDocument::RequireFormat(Link, "UMF.UbtHostLinkReceipt", {1});
	const auto& Receipt = Link.at("ueTargetReceipt");
	const auto ReceiptPath = Path::PathFromUtf8(JsonDocument::Text(Receipt, "path"));
	if (Hash::HashFile(ReceiptPath) != JsonDocument::Text(Receipt, "contentHash"))
	{
		throw std::runtime_error("The UE target receipt changed after host link verification.");
	}
	const auto Target = JsonDocument::ReadJson(ReceiptPath);
	const auto TargetPlatform = JsonDocument::Text(Target, "Platform");
	const auto TargetArchitecture = JsonDocument::Text(Target, "Architecture");
	const auto Configuration = JsonDocument::Text(Target, "Configuration");
	const auto& Owners = Link.at("binaries");
	if (Target.at("TargetType") != "Game" || Owners.empty() || Link.at("platform") != Target.at("Platform") ||
	    Link.at("architecture") != Target.at("Architecture") || Link.at("configuration") != Configuration ||
	    Link.at("target") != Target.at("TargetName") || (Configuration != "Development" && Configuration != "Shipping"))
	{
		throw std::runtime_error(
		    "A verified Development or Shipping Game link receipt is required to publish a release.");
	}
	const auto SdkPlugin = JsonDocument::Text(Manifest, "pluginName");
	const auto Plugins = Target.value("BuildPlugins", Json::array());
	if (!Plugins.is_array() || std::find(Plugins.begin(), Plugins.end(), SdkPlugin) == Plugins.end())
	{
		throw std::runtime_error("The verified Game target must include the SDK Runtime plugin " + SdkPlugin + ".");
	}
	for (const auto* Field : {"contractHash", "projectionHash", "nativeABIHash"})
	{
		if (Link.at(Field) != Manifest.at(Field))
		{
			throw std::runtime_error("The SDK is incompatible with the staged Game: " + std::string(Field));
		}
	}
	const auto Project = Path::ResolvePath(ReceiptPath.parent_path(), JsonDocument::Text(Target, "Project"));
	const auto Stage = fs::canonical(Path::FileSystemPath(StagedProject));
	if (Stage.filename() != Project.stem())
	{
		throw std::runtime_error("The stage must point to the staged game project directory.");
	}
	fs::path Executable;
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
		if (Hash::HashFile(StagedImage) != JsonDocument::Text(Owner, "contentHash"))
		{
			throw std::runtime_error("The staged image differs from the verified Game link: " +
			                         Path::PathToUtf8(Relative));
		}
	}
	const auto Registry = fs::canonical(Path::FileSystemPath(RegistryFile));
	const auto CookPlatform = Path::PathToUtf8(Registry.parent_path().filename());
	const auto ExpectedCookPlatform = TargetPlatform == "Win64" ? "Windows" : TargetPlatform;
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
	const auto Contract = Bundle / "Contract/SdkContract.json";
	const auto RegistryHash = Hash::HashFile(Registry);
	const auto CookedRegistry =
	    Project.parent_path() / "Saved/Cooked" / CookPlatform / Project.stem() / "AssetRegistry.bin";
	if (!fs::is_regular_file(Path::FileSystemPath(CookedRegistry)) || Hash::HashFile(CookedRegistry) != RegistryHash)
	{
		throw std::runtime_error("The selected release registry does not match the cooked registry for " +
		                         Path::PathToUtf8(Project) + ". Expected " + Path::PathToUtf8(CookedRegistry) + ".");
	}
	if (Executable.empty())
	{
		throw std::runtime_error("The Game release requires a verified monolithic executable.");
	}
	const auto Inputs = JsonDocument::ReadJson(Support);
	for (const auto* Field : {"buildPublicKey", "cookInputsHash"})
	{
		Hash::RequireDigest(JsonDocument::Text(Inputs, Field), Field);
	}
	const auto& Version = Target.at("Version");
	const auto Branch = Version.at("BranchName").get<std::string>();
	const auto EngineVersion = Version.at("MajorVersion").dump() + "." + Version.at("MinorVersion").dump() + "." +
	                           Version.at("PatchVersion").dump() + "-" + Version.at("Changelist").dump() +
	                           (Branch.empty() ? "" : "+" + Branch);
	const Json ReleaseInfo = {{"format", "UMF.GameRelease"},
	                          {"schemaVersion", 2},
	                          {"engineVersion", EngineVersion},
	                          {"buildPublicKey", Inputs.at("buildPublicKey")},
	                          {"macTeamId", Inputs.value("macTeamId", std::string())},
	                          {"cookInputsHash", Inputs.at("cookInputsHash")},
	                          {"projectionHash", Link.at("projectionHash")},
	                          {"nativeABIHash", Link.at("nativeABIHash")},
	                          {"baseReleaseVersion", Release},
	                          {"baseRegistrySha256", RegistryHash},
	                          {"backend", ReadBackend(Stage)},
	                          {"targetPlatform", TargetPlatform},
	                          {"targetArchitecture", TargetArchitecture},
	                          {"cookPlatform", CookPlatform},
	                          {"cookConfiguration", Configuration},
	                          {"sdkContractSha256", Hash::HashFile(Contract)},
	                          {"contractHash", Link.at("contractHash")},
	                          {"sdkVersion", Manifest.at("sdkVersion")},
	                          {"sdkFingerprint", Manifest.at("inputFingerprint")}};
	const auto Bytes = ReleaseInfo.dump(2) + '\n';
	const auto ReleaseRoot = TargetPlatform == "Mac" && Executable.parent_path().filename() == "MacOS"
	                             ? Executable.parent_path().parent_path() / "Resources"
	                             : Executable.parent_path();
	const auto Sidecar = ReleaseRoot / "ModRuntimeRelease.json";
	const auto Destination = fs::weakly_canonical(Path::FileSystemPath(Output));
	if (PathRelations::IsInside(Destination, Bundle) || PathRelations::IsInside(Destination, Stage) ||
	    PathRelations::IsInside(Bundle, Destination) || PathRelations::IsInside(Stage, Destination))
	{
		throw std::runtime_error("Use a separate output directory for the immutable release kit.");
	}
	const BuildLock PublishLock(Destination);
	const BuildLock StageLock(Sidecar);
	if (fs::exists(Sidecar) && File::ReadFile(Sidecar) != Bytes)
	{
		throw std::runtime_error("Use a fresh game stage for a different release.");
	}
	if (fs::exists(Destination))
	{
		throw std::runtime_error("The published release kit is immutable.");
	}
	const Workspace Incoming(Destination.parent_path());
	const auto Kit = Incoming.Root / "Kit";
	const auto PublishedRegistry = Kit / "Releases" / Release / CookPlatform / "AssetRegistry.bin";
	StageFiles::CopyTree(Registry.parent_path(), PublishedRegistry.parent_path());
	StageFiles::CopyTree(Bundle / "Native", Kit / "Native");
	StageFiles::CopyFile(Contract, Kit / "SdkContract.json");
	if (Hash::HashFile(PublishedRegistry) != RegistryHash)
	{
		throw std::runtime_error("The base Asset Registry changed during publication.");
	}
	File::WriteFileAtomically(Kit / "GameRelease.json", Bytes);
	File::WriteFileAtomically(Sidecar, Bytes);
	fs::rename(Path::FileSystemPath(Kit), Path::FileSystemPath(Destination));
	return {
	    {"release", ReleaseInfo}, {"stageMetadata", Path::PathToUtf8(Sidecar)}, {"kit", Path::PathToUtf8(Destination)}};
}
} // namespace Mod::SdkTool
