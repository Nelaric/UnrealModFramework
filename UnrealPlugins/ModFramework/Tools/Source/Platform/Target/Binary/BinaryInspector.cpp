// Copyright (c) 2026 Nelaric Contributors
/** @file BinaryInspector.cpp
 * @brief Checks native image identity and target-specific link symbols.
 */
#include "BinaryInspector.h"

#include "ImageReader.h"

#include "Host/Files/Path.h"
#include "Target/GameTarget.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

namespace
{
enum class ImageArchitecture
{
	X64,
	Arm64
};
enum class ImageKind
{
	Executable,
	DynamicLibrary
};

struct ImageSpecification
{
	std::uint64_t Size;
	ImageArchitecture Architecture;
	ImageKind Kind;
	std::string_view LinkWitness;
	std::string_view Platform;
};

class IBinaryImageValidator
{
public:
	virtual ~IBinaryImageValidator() = default;
	virtual void Validate(std::ifstream& Stream, const ImageSpecification& Image) const = 0;
};

class PEImageValidator final : public IBinaryImageValidator
{
public:
	void Validate(std::ifstream& Stream, const ImageSpecification& Image) const override
	{
		const std::string Dos = ImageReader::ReadHeader(Stream, 0, 64);
		const auto PeOffset = ImageReader::Integer(Dos, 60, 4);
		const std::string Header = ImageReader::ReadHeader(Stream, PeOffset, 26);
		const bool bDll = (ImageReader::Integer(Header, 22, 2) & 0x2000) != 0;
		if (!Dos.starts_with("MZ") || Header.substr(0, 4) != std::string("PE\0\0", 4) ||
		    ImageReader::Integer(Header, 4, 2) != (Image.Architecture == ImageArchitecture::X64 ? 0x8664u : 0xaa64u) ||
		    ImageReader::Integer(Header, 20, 2) < 2 || ImageReader::Integer(Header, 24, 2) != 0x20b ||
		    bDll != (Image.Kind == ImageKind::DynamicLibrary) || (ImageReader::Integer(Header, 22, 2) & 0x0002) == 0)
		{
			throw std::runtime_error("Linked PE image kind or architecture mismatch.");
		}
		if (!Image.LinkWitness.empty())
		{
			ImageReader::RequirePeExport(Stream, PeOffset, Header, Image.LinkWitness);
		}
	}
};

class ELFImageValidator final : public IBinaryImageValidator
{
public:
	void Validate(std::ifstream& Stream, const ImageSpecification& Image) const override
	{
		const std::string Header = ImageReader::ReadHeader(Stream, 0, 64);
		const std::uint32_t Type = ImageReader::Integer(Header, 16, 2);
		if (Header.substr(0, 4) != std::string("\x7f"
		                                       "ELF",
		                                       4) ||
		    Header[4] != 2 || Header[5] != 1 ||
		    ImageReader::Integer(Header, 18, 2) != (Image.Architecture == ImageArchitecture::X64 ? 62u : 183u) ||
		    (Type != 2 && Type != 3) || Header[6] != 1 || ImageReader::Integer(Header, 20, 4) != 1)
		{
			throw std::runtime_error("Linked ELF image kind or architecture mismatch.");
		}
		if (!Image.LinkWitness.empty())
		{
			ImageReader::RequireElfSymbol(Stream, Header, Image.Size, Image.LinkWitness, Image.Platform == "Android");
		}
		if (ImageReader::IsElfExecutable(Stream, Header, Image.Size, Image.Platform == "Android") !=
		    (Image.Kind == ImageKind::Executable))
		{
			throw std::runtime_error("Linked ELF image is not the requested executable/shared-library kind.");
		}
	}
};

class MachOImageValidator final : public IBinaryImageValidator
{
public:
	void Validate(std::ifstream& Stream, const ImageSpecification& Image) const override
	{
		const std::string Header = ImageReader::ReadHeader(Stream, 0, 32);
		const std::uint32_t Type = ImageReader::Integer(Header, 12, 4);
		if (ImageReader::Integer(Header, 0, 4) != 0xfeedfacf ||
		    ImageReader::Integer(Header, 4, 4) !=
		        (Image.Architecture == ImageArchitecture::X64 ? 0x01000007u : 0x0100000cu) ||
		    (Image.Kind == ImageKind::Executable ? Type != 2 : Type != 6 && Type != 8))
		{
			throw std::runtime_error("Linked Mach-O image kind or architecture mismatch; fat images are unsupported.");
		}
		ImageReader::RequireApplePlatform(Stream, Header, Image.Size, Image.Platform == "IOS");
		if (!Image.LinkWitness.empty())
		{
			ImageReader::RequireMachSymbol(Stream, Header, Image.Size, Image.LinkWitness, Image.Platform == "IOS");
		}
	}
};

const IBinaryImageValidator& ValidatorFor(std::string_view Platform)
{
	static const PEImageValidator PE;
	static const ELFImageValidator ELF;
	static const MachOImageValidator MachO;
	if (Platform == "Win64")
	{
		return PE;
	}
	if (Platform == "Linux" || Platform == "LinuxArm64" || Platform == "Android")
	{
		return ELF;
	}
	if (Platform == "Mac" || Platform == "IOS")
	{
		return MachO;
	}
	throw std::runtime_error("Unsupported linked binary target or kind.");
}

void ValidateImage(std::ifstream& Stream, std::uint64_t Size, std::string_view Platform, std::string_view Architecture,
                   std::string_view Kind, std::string_view LinkWitness)
{
	if ((Architecture != "x64" && Architecture != "arm64") || (Kind != "Executable" && Kind != "DynamicLibrary") ||
	    (Tools::GameTarget::IsMobile(Platform) && !Tools::GameTarget::IsMobileTarget(Platform, Architecture)) ||
	    (Platform == "Android" && Kind != "DynamicLibrary") || (Platform == "IOS" && Kind != "Executable"))
	{
		throw std::runtime_error("Unsupported linked binary target or kind.");
	}
	const ImageSpecification Image{Size, Architecture == "x64" ? ImageArchitecture::X64 : ImageArchitecture::Arm64,
	                               Kind == "Executable" ? ImageKind::Executable : ImageKind::DynamicLibrary,
	                               LinkWitness, Platform};
	ValidatorFor(Platform).Validate(Stream, Image);
}
} // namespace

fs::path BinaryInspector::LaunchImage(const fs::path& Product, std::string_view Platform)
{
	if ((Platform != "Mac" && Platform != "IOS") || Product.extension() != ".app" ||
	    !fs::is_directory(Path::FileSystemPath(Product)))
	{
		return Product;
	}
	// UBT can publish the application bundle or its inner executable.
	// Do not accept an arbitrary sibling executable from the bundle.
	const auto Name = Path::PathToUtf8(Product.stem());
	const auto File = Path::ResolveGeneratedPath(Product, Platform == "Mac" ? "Contents/MacOS/" + Name : Name);
	if (!fs::is_regular_file(Path::FileSystemPath(File)))
	{
		throw std::runtime_error("Missing Apple application executable in " + Path::PathToUtf8(Product));
	}
	return File;
}

void BinaryInspector::ValidateHostBinary(const fs::path& Path, std::string_view Platform, std::string_view Architecture,
                                         std::string_view Kind, std::string_view LinkWitness)
{
	const auto NativePath = Path::FileSystemPath(Path);
	if (!fs::is_regular_file(NativePath))
	{
		throw std::runtime_error("Linked binary is missing: " + Path::PathToUtf8(Path));
	}
	std::ifstream Stream(NativePath, std::ios::binary);
	if (!Stream)
	{
		throw std::runtime_error("Cannot open linked binary: " + Path::PathToUtf8(Path));
	}
	ValidateImage(Stream, fs::file_size(NativePath), Platform, Architecture, Kind, LinkWitness);
}

} // namespace Mod::BuildTool
