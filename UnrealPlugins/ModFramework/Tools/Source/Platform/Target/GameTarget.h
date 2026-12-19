// Copyright (c) 2026 Nelaric Contributors
/** @file GameTarget.h
 * @brief Identifies a cooked Game independently of the machine running
 * ModTool.
 */
#pragma once

#include <string_view>

namespace Mod::Tools::GameTarget
{
/** @brief Normalize names from the native toolchain and Android ABI folders
 * at input boundaries.
 * @param Name CPU or ABI spelling reported by a toolchain.
 * @return The normalized architecture key, or the original unknown name.
 */
inline constexpr std::string_view Architecture(std::string_view Name)
{
	if (Name == "aarch64" || Name == "arm64-v8a" || Name == "ARM64")
	{
		return "arm64";
	}
	if (Name == "x86_64" || Name == "amd64" || Name == "X64")
	{
		return "x64";
	}
	return Name;
}

/** @brief Check a desktop game target against the supported CPU pairs.
 * @param Platform Unreal target platform name.
 * @param Arch Normalized CPU architecture of the game.
 * @return Whether a single desktop build matches a supported game
 * architecture.
 */
inline constexpr bool IsDesktopTarget(std::string_view Platform, std::string_view Arch)
{
	return ((Platform == "Win64" || Platform == "Linux") && Arch == "x64") ||
	       (Platform == "Mac" && (Arch == "x64" || Arch == "arm64"));
}

/** @brief Classify the game platform independently of the build host.
 * @param Platform Unreal target platform name.
 * @return Whether the platform uses a mobile game image.
 */
inline constexpr bool IsMobile(std::string_view Platform)
{
	return Platform == "Android" || Platform == "IOS";
}

/** @brief Check a mobile build against the supported device targets.
 * @param Platform Unreal target platform name.
 * @param Arch Normalized device architecture.
 * @return Whether this is a supported ARM64 device target.
 */
inline constexpr bool IsMobileTarget(std::string_view Platform, std::string_view Arch)
{
	return IsMobile(Platform) && Arch == "arm64";
}

/** @brief Identify games with a native portable content writer.
 * @param Platform Name of the target game platform.
 * @param Arch Normalized CPU architecture for the game.
 * @return True for the five supported runtime combinations.
 */
inline constexpr bool IsPortableTarget(std::string_view Platform, std::string_view Arch)
{
	return IsMobileTarget(Platform, Arch) ||
	       (IsDesktopTarget(Platform, Arch) && (Platform != "Mac" || Arch == "arm64"));
}

/** @brief Match a build receipt to one supported game target.
 * @param Platform Requested Unreal platform.
 * @param Arch Normalized architecture requested by the game build.
 * @param Receipt Architecture spelling recorded by UBT.
 * @return Whether the receipt describes exactly the requested game target.
 */
inline constexpr bool MatchesReceipt(std::string_view Platform, std::string_view Arch, std::string_view Receipt)
{
	return (IsDesktopTarget(Platform, Arch) || IsMobileTarget(Platform, Arch)) && Architecture(Receipt) == Arch;
}

/** @brief Select the cook flavor associated with the game platform.
 * @param Platform Unreal target name before cook flavor conversion.
 * @return UE cook identifier for a game platform.
 */
inline constexpr std::string_view CookPlatform(std::string_view Platform)
{
	if (Platform == "Win64")
	{
		return "Windows";
	}
	return Platform == "Android" ? "Android_ASTC" : Platform;
}

/** @brief Identify the device binary in a mobile build receipt.
 * @param Platform Unreal mobile target name.
 * @param Arch Normalized CPU architecture requested for the device.
 * @param Product Candidate build product path from the receipt.
 * @param Type UBT product type associated with the path.
 * @param Launch Launch executable recorded for the packaged game.
 * @return Whether a UBT product identifies the native device image for this
 * architecture.
 */
inline constexpr bool IsMobileImage(std::string_view Platform, std::string_view Arch, std::string_view Product,
                                    std::string_view Type, std::string_view Launch)
{
	if (!IsMobileTarget(Platform, Arch))
	{
		return false;
	}
	if (Platform == "IOS")
	{
		return Product.starts_with("$(ProjectDir)/Binaries/IOS/") && Type == "Executable" && Product == Launch &&
		       !Product.ends_with(".stub") && !Product.ends_with(".ipa");
	}
	if (!Product.starts_with("$(ProjectDir)/Binaries/Android/") || (Type != "Executable" && Type != "DynamicLibrary"))
	{
		return false;
	}
	return Product.ends_with("-arm64.so") || Product.ends_with("-arm64-v8a.so") ||
	       Product.ends_with("/arm64-v8a/libUnreal.so");
}
} // namespace Mod::Tools::GameTarget
