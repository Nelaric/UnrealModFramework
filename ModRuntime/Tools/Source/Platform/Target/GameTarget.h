// Copyright (c) 2026 Nelaric Contributors
/** @file GameTarget.h
 * @brief Defines game and Editor target identities for ModTool.
 */
#pragma once

#include <string_view>

/// Matches UBT variants independently of the machine running ModTool.
namespace Mod::Tools::GameTarget
{
/** @brief Normalizes toolchain and Android ABI architecture names.
 * @param Name CPU spelling from a native build or receipt.
 * @return A canonical CPU name or the original view for other values.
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

/** @brief Resolves the game CPU independently of the Editor CPU.
 * @param Platform UBT desktop platform name.
 * @return A canonical CPU name or an empty view for other platforms.
 */
inline constexpr std::string_view DesktopArchitecture(std::string_view Platform)
{
	if (Platform == "Win64" || Platform == "Linux")
	{
		return "x64";
	}
	return Platform == "Mac" ? "arm64" : "";
}

/** @brief Checks a desktop game target.
 * @param Platform UBT platform name.
 * @param Arch Canonical CPU name.
 * @validation Compares the CPU with DesktopArchitecture.
 * @return True for a supported single-architecture desktop game.
 */
inline constexpr bool IsDesktopTarget(std::string_view Platform, std::string_view Arch)
{
	return !Arch.empty() && Arch == DesktopArchitecture(Platform);
}

/** @brief Checks the CPU of the Editor producing metadata.
 * @param Platform UBT platform name.
 * @param Arch Canonical CPU name.
 * @validation Accepts desktop targets and the Intel Mac Editor.
 * @return True when the pair can produce game metadata.
 */
inline constexpr bool IsEditorTarget(std::string_view Platform, std::string_view Arch)
{
	return IsDesktopTarget(Platform, Arch) || (Platform == "Mac" && Arch == "x64");
}

/** @brief Identifies mobile game platforms.
 * @param Platform UBT platform name.
 * @return True for Android or iOS.
 */
inline constexpr bool IsMobile(std::string_view Platform)
{
	return Platform == "Android" || Platform == "IOS";
}

/** @brief Checks a mobile game target.
 * @param Platform UBT platform name.
 * @param Arch Canonical CPU name.
 * @validation Requires ARM64 on a platform recognized by IsMobile.
 * @return True for a supported device target.
 */
inline constexpr bool IsMobileTarget(std::string_view Platform, std::string_view Arch)
{
	return IsMobile(Platform) && Arch == "arm64";
}

/** @brief Verifies a game receipt.
 * @param Platform UBT platform name.
 * @param Arch Requested canonical CPU name.
 * @param Receipt CPU name from UBT.
 * @validation Requires a supported game and a matching normalized CPU.
 * @return True when the game receipt matches the requested game.
 */
inline constexpr bool MatchesReceipt(std::string_view Platform, std::string_view Arch, std::string_view Receipt)
{
	return (IsDesktopTarget(Platform, Arch) || IsMobileTarget(Platform, Arch)) && Architecture(Receipt) == Arch;
}

/** @brief Identifies desktop images from the original native hook ABI.
 * @param Platform UBT platform of the original image.
 * @param Arch Canonical architecture from the host request.
 * @return True for a native hook image that the binary reader supports.
 * @note This does not grant game or portable content compatibility.
 */
inline constexpr bool IsNativeHookImage(std::string_view Platform, std::string_view Arch)
{
	return IsEditorTarget(Platform, Arch) || (Arch == "arm64" && (Platform == "Win64" || Platform == "LinuxArm64"));
}

/** @brief Verifies a host build receipt for finalization.
 * @param Platform UBT platform name.
 * @param Arch Requested canonical CPU name.
 * @param Receipt CPU name from UBT.
 * @param Type Explicit UBT target type. Legacy receipts are separate.
 * @validation Only an explicit Editor receipt can name an Editor-only CPU.
 * @return True when the receipt matches a supported host variant.
 */
inline constexpr bool MatchesHostReceipt(std::string_view Platform, std::string_view Arch, std::string_view Receipt,
                                         std::string_view Type)
{
	if (Type == "Editor")
	{
		return IsEditorTarget(Platform, Arch) && Architecture(Receipt) == Arch;
	}
	return (Type == "Game" || Type == "Client" || (Type == "Server" && !IsMobile(Platform))) &&
	       MatchesReceipt(Platform, Arch, Receipt);
}

/** @brief Maps UBT platform names to cook identifiers.
 * @param Platform UBT game platform name.
 * @return UE cook identifier, borrowing the input for unchanged names.
 */
inline constexpr std::string_view CookPlatform(std::string_view Platform)
{
	if (Platform == "Win64")
	{
		return "Windows";
	}
	return Platform == "Android" ? "Android_ASTC" : Platform;
}

/** @brief Identifies a mobile game image among UBT products.
 * @param Platform UBT device platform name.
 * @param Arch Canonical CPU name.
 * @param Product Relative product path from the receipt.
 * @param Type UBT product type.
 * @param Launch Launch path from the receipt.
 * @validation Requires a supported target and a matching image path.
 * @return True for an Android library or iOS launch executable.
 */
inline constexpr bool IsMobileImage(std::string_view Platform, std::string_view Arch, std::string_view Product,
                                    std::string_view Type, std::string_view Launch)
{
	if (!IsMobileTarget(Platform, Arch) || Product.find_first_of("\\:") != Product.npos ||
	    Product.find("/../") != Product.npos || Product.find("/./") != Product.npos ||
	    Product.find("//") != Product.npos || Product.ends_with("/") || Product.ends_with("/..") ||
	    Product.ends_with("/."))
	{
		return false;
	}
	if (Platform == "IOS")
	{
		return Product.starts_with("$(ProjectDir)/Binaries/IOS/") && Type == "Executable" && Product == Launch &&
		       !Product.ends_with(".stub") && !Product.ends_with(".ipa");
	}
	// UBT may omit Launch for a library-only Android receipt. When
	// present it must identify the same ABI product as the linker.
	if (!Product.starts_with("$(ProjectDir)/Binaries/Android/") || (Type != "Executable" && Type != "DynamicLibrary") ||
	    (!Launch.empty() && Launch != Product))
	{
		return false;
	}
	return Product.ends_with("-arm64.so") || Product.ends_with("-arm64-v8a.so") ||
	       Product.ends_with("/arm64-v8a/libUnreal.so");
}
} // namespace Mod::Tools::GameTarget
