// Copyright (c) 2026 Nelaric Contributors
#include "Path.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <Windows.h>
#endif

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

bool Path::Less::operator()(const fs::path& Left, const fs::path& Right) const
{
#ifdef _WIN32
	const int Comparison = CompareStringOrdinal(Left.c_str(), -1, Right.c_str(), -1, TRUE);
	if (Comparison == 0)
	{
		throw std::runtime_error("Failed to compare Windows paths.");
	}
	return Comparison == CSTR_LESS_THAN;
#else
	return Left < Right;
#endif
}

bool Path::SamePath(const fs::path& Left, const fs::path& Right)
{
	const auto NormalLeft = Left.lexically_normal().make_preferred();
	const auto NormalRight = Right.lexically_normal().make_preferred();
#ifdef _WIN32
	return CompareStringOrdinal(NormalLeft.c_str(), -1, NormalRight.c_str(), -1, TRUE) == CSTR_EQUAL;
#else
	return NormalLeft == NormalRight;
#endif
}

bool Path::IsInside(const fs::path& Child, const fs::path& Root)
{
	const auto NormalChild = Child.lexically_normal();
	const auto NormalRoot = Root.lexically_normal();
	auto Part = NormalChild.begin();
	for (const auto& RootPart : NormalRoot)
	{
		if (!RootPart.empty())
		{
			if (Part == NormalChild.end() || !SamePath(*Part, RootPart))
			{
				return false;
			}
			++Part;
		}
	}
	return true;
}

bool Path::IsDirectoryLink(const fs::path& Directory)
{
#ifdef _WIN32
	const auto Attributes = GetFileAttributesW(FileSystemPath(Directory).c_str());
	constexpr DWORD Flags = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT;
	return Attributes != INVALID_FILE_ATTRIBUTES && (Attributes & Flags) == Flags;
#else
	return fs::is_symlink(fs::symlink_status(Directory)) && fs::is_directory(Directory);
#endif
}

std::string Path::ComparisonKey(const fs::path& File)
{
	auto Key = PathToUtf8(fs::absolute(File).lexically_normal());
#ifdef _WIN32
	std::ranges::transform(Key, Key.begin(),
	                       [](unsigned char Character) { return static_cast<char>(std::tolower(Character)); });
#endif
	return Key;
}

std::string Path::PathToUtf8(const fs::path& Path)
{
	const std::u8string Text = Path.generic_u8string();
	return {Text.begin(), Text.end()};
}

fs::path Path::PathFromUtf8(std::string_view Text)
{
	if (Text.find('\0') != std::string_view::npos)
	{
		throw std::runtime_error("A path contains a NUL character.");
	}
	std::u8string Utf8;
	for (unsigned char Character : Text)
	{
		Utf8.push_back(static_cast<char8_t>(Character));
	}
	return fs::path(Utf8);
}

fs::path Path::FileSystemPath(const fs::path& Path)
{
#ifdef _WIN32
	if (!Path.empty())
	{
		const fs::path Absolute = fs::absolute(Path).lexically_normal().make_preferred();
		const std::wstring& Native = Absolute.native();
		if (Native.starts_with(LR"(\\?\)") || Native.starts_with(LR"(\\.\)"))
		{
			return Absolute;
		}
		if (Native.starts_with(LR"(\\)"))
		{
			return fs::path(LR"(\\?\UNC\)" + Native.substr(2));
		}
		return fs::path(LR"(\\?\)" + Native);
	}
#endif
	return Path;
}

fs::path Path::WeaklyCanonical(const fs::path& File)
{
#ifdef _WIN32
	const fs::path Native = FileSystemPath(File);
	std::error_code Error;
	const fs::path Resolved = fs::weakly_canonical(Native, Error);
	if (!Error)
	{
		return Resolved;
	}
	// MSVC can report access denied for an absent extended-length path. Resolve the
	// existing prefix so junctions and the canonical drive spelling are preserved.
	if (Error == std::errc::permission_denied)
	{
		auto Parent = Native;
		while (Parent.has_relative_path() && !fs::exists(fs::symlink_status(Parent)))
		{
			Parent = Parent.parent_path();
		}
		if (Parent != Native)
		{
			return (fs::canonical(Parent) / Native.lexically_relative(Parent)).lexically_normal();
		}
	}
	throw fs::filesystem_error("weakly_canonical", Native, Error);
#else
	return fs::weakly_canonical(File);
#endif
}

fs::path Path::ResolvePath(const fs::path& Base, std::string_view Text)
{
	if (Text.empty())
	{
		throw std::runtime_error("A required path is empty.");
	}
	return WeaklyCanonical(fs::absolute(Base / PathFromUtf8(Text)));
}

fs::path Path::ResolveGeneratedPath(const fs::path& Root, std::string_view Text)
{
	const fs::path Relative = PathFromUtf8(Text);
	if (Relative.empty() || Relative.is_absolute() || Relative.has_root_name())
	{
		throw std::runtime_error("Generated paths must be relative: " + std::string(Text));
	}
	for (const fs::path& Part : Relative)
	{
		if (Part == "..")
		{
			throw std::runtime_error("Generated paths cannot contain '..': " + std::string(Text));
		}
	}
	const fs::path Resolved = ResolvePath(Root, Text);
	const fs::path Inside = FileSystemPath(Resolved).lexically_relative(FileSystemPath(Root));
	if (Inside.empty() || Inside == "." || *Inside.begin() == "..")
	{
		throw std::runtime_error("Generated path escapes its root: " + std::string(Text));
	}
	return Resolved;
}
} // namespace Mod::BuildTool
