// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeTarget.h
 * @brief Identifies the loadable binary format and processor target.
 * @details Part of the ModLoader module.
 */
#pragma once

#include "CoreMinimal.h"
#include "ModNativeImage.h"

namespace Mod::Native
{
/// Values used to distinguish architecture in Mod loading and mounting.
enum class EArchitecture : uint8
{
	/// The x86-64 native target.
	X64,
	/// The AArch64 native target.
	Arm64
};

/** @brief Native image format allowed by a package target, including
 * content-only targets.
 */
enum class EImageFormat : uint8
{
	/// Portable Executable image used by Windows.
	Pe,
	/// ELF shared image used by Linux.
	Elf,
	/// Mach-O image used by macOS.
	MachO,
	/// The target can only carry cooked game content.
	None
};

/// Provides target support for Mod loading and mounting.
struct FTarget
{
	/// CPU architecture that the selected build targets.
	EArchitecture Architecture;
	/// Records the format selected for the target.
	EImageFormat Format;

	/** @brief Returns the suffix associated with the target.
	 * @return Text result for suffix.
	 */
	const TCHAR* GetSuffix() const
	{
		switch (Format)
		{
		case EImageFormat::Pe:
			return TEXT(".dll");
		case EImageFormat::Elf:
			return TEXT(".so");
		case EImageFormat::MachO:
			return TEXT(".dylib");
		case EImageFormat::None:
			return TEXT("");
		}
		return TEXT("");
	}
};

/** @brief Returns the host architecture associated with Mod loading and
 * mounting.
 * @return Text result for host architecture.
 */
inline const TCHAR* GetHostArchitecture()
{
#if defined(_M_ARM64EC)
	return TEXT("");
#elif PLATFORM_64BITS && PLATFORM_CPU_ARM_FAMILY
	return TEXT("arm64");
#elif PLATFORM_64BITS && PLATFORM_CPU_X86_FAMILY
	return TEXT("x64");
#else
	return TEXT("");
#endif
}

/** @brief Checks the current value against mac os image.
 * @param Image Image supplied for the current operation.
 * @param bX64 Whether to apply the x 64 behavior.
 * @return True when the mac os image condition holds.
 */
inline bool MatchesMacOSImage(const FImageFile& Image, bool bX64)
{
	// Read the thin Mach-O 64 header and require a macOS deployment command.
	uint32 Header[8]{};
	if (!Image.Read(0, Header) || Header[0] != 0xfeedfacf || Header[1] != (bX64 ? 0x01000007u : 0x0100000cu) ||
	    Header[3] != 6 || !Image.Contains(sizeof(Header), Header[5]) || Header[4] > Header[5] / 8)
	{
		return false;
	}
	constexpr uint32 MacOSPlatform = 1;
	constexpr uint32 BuildVersion = 0x32;
	constexpr uint32 VersionMinMacOS = 0x24;
	constexpr uint32 VersionMinIPhoneOS = 0x25;
	constexpr uint32 VersionMinTvOS = 0x2f;
	constexpr uint32 VersionMinWatchOS = 0x30;
	bool bMacOS = false;
	uint64 Offset = sizeof(Header);
	const uint64 End = Offset + Header[5];
	for (uint32 Index = 0; Index < Header[4]; ++Index)
	{
		uint32 Command[2]{};
		if (End - Offset < sizeof(Command) || !Image.Read(Offset, Command) || Command[1] < sizeof(Command) ||
		    Command[1] % 8 != 0 || Command[1] > End - Offset)
		{
			return false;
		}
		switch (Command[0])
		{
		case BuildVersion:
		{
			uint32 Platform = 0;
			if (bMacOS || Command[1] < 24 || !Image.Read(Offset + sizeof(Command), Platform) ||
			    Platform != MacOSPlatform)
			{
				return false;
			}
			bMacOS = true;
			break;
		}
		case VersionMinMacOS:
			if (bMacOS || Command[1] < 16)
			{
				return false;
			}
			bMacOS = true;
			break;
		case VersionMinIPhoneOS:
		case VersionMinTvOS:
		case VersionMinWatchOS:
			return false;
		default:
			break;
		}
		Offset += Command[1];
	}
	return bMacOS && Offset == End;
}

/** @brief Checks the shared library format and CPU of the staged image.
 * @param Image Image supplied for the current operation.
 * @param Target Target supplied for the current operation.
 * @return True when the image condition holds.
 */
inline bool MatchesImage(const FImageFile& Image, const FTarget& Target)
{
	const bool bX64 = Target.Architecture == EArchitecture::X64;
	switch (Target.Format)
	{
	case EImageFormat::Pe:
	{
		uint16 DosMagic = 0;
		uint32 PeOffset = 0;
		uint32 Signature = 0;
		uint16 Machine = 0;
		uint16 OptionalSize = 0;
		uint16 Characteristics = 0;
		uint16 OptionalMagic = 0;
		if (!Image.Read(0, DosMagic) || DosMagic != 0x5a4d || !Image.Read(0x3c, PeOffset) || PeOffset < 64)
		{
			return false;
		}
		const uint64 Offset = PeOffset;
		return Image.Read(Offset, Signature) && Signature == 0x00004550 && Image.Read(Offset + 4, Machine) &&
		       Machine == (bX64 ? 0x8664 : 0xaa64) && Image.Read(Offset + 20, OptionalSize) &&
		       OptionalSize >= sizeof(OptionalMagic) && Image.Read(Offset + 22, Characteristics) &&
		       (Characteristics & 0x2000) != 0 && Image.Contains(Offset + 24, OptionalSize) &&
		       Image.Read(Offset + 24, OptionalMagic) && OptionalMagic == 0x20b;
	}
	case EImageFormat::Elf:
	{
		uint8 Ident[16]{};
		uint16 Type = 0;
		uint16 Machine = 0;
		return Image.Contains(0, 64) && Image.Read(0, Ident) && Ident[0] == 0x7f && Ident[1] == 'E' &&
		       Ident[2] == 'L' && Ident[3] == 'F' && Ident[4] == 2 && Ident[5] == 1 && Ident[6] == 1 &&
		       (Ident[7] == 0 || Ident[7] == 3) && Image.Read(16, Type) && Type == 3 && Image.Read(18, Machine) &&
		       Machine == (bX64 ? 62 : 183);
	}
	case EImageFormat::MachO:
		return MatchesMacOSImage(Image, bX64);
	case EImageFormat::None:
		return false;
	}
	return false;
}
} // namespace Mod::Native
