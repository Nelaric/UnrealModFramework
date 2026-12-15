// Copyright (c) 2026 Nelaric Contributors
#include "CompilerDependencies.h"

#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "HostBuild/ArchiveBuild/ContextDocument.h"

#include <cctype>
#include <cstddef>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <vector>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

std::vector<fs::path> CompilerDependencies::ReadDependencyFile(const fs::path& Path, std::string_view Format,
                                                               const fs::path& WorkingDirectory)
{
	std::vector<fs::path> Result;
	if (Format == "msvc-json")
	{
		const Json Data = ContextDocument::ReadJson(Path).at("Data");
		if ((!Data.value("ImportedModules", Json::array()).empty()) ||
		    (!Data.value("ImportedHeaderUnits", Json::array()).empty()))
		{
			throw std::runtime_error("C++ module/header-unit dependencies need a separate MBT profile.");
		}
		for (const Json& Include : Data.at("Includes"))
		{
			Result.push_back(Path::ResolvePath(WorkingDirectory, Include.get<std::string>()));
		}
	}
	else
	{
		const std::string Contents = File::ReadFile(Path);
		std::string Rule;
		for (std::size_t Index = 0; Index < Contents.size(); ++Index)
		{
			if (Contents[Index] == '\\' && Index + 1 < Contents.size() &&
			    (Contents[Index + 1] == '\n' || Contents[Index + 1] == '\r'))
			{
				++Index;
				if (Contents[Index] == '\r' && Index + 1 < Contents.size() && Contents[Index + 1] == '\n')
				{
					++Index;
				}
				Rule.push_back(' ');
			}
			else if (Contents[Index] == '\n' || Contents[Index] == '\r')
			{
				break;
			}
			else
			{
				Rule.push_back(Contents[Index]);
			}
		}
		std::size_t Colon = std::string::npos;
		for (std::size_t Index = 0; Index < Rule.size(); ++Index)
		{
			if (Rule[Index] == '\\')
			{
				++Index;
			}
			else if (Rule[Index] == ':' &&
			         (Index + 1 == Rule.size() || std::isspace(static_cast<unsigned char>(Rule[Index + 1]))))
			{
				Colon = Index;
				break;
			}
		}
		if (Colon == std::string::npos)
		{
			throw std::runtime_error("Invalid Make dependency rule.");
		}
		std::string Token;
		for (std::size_t Index = Colon + 1; Index <= Rule.size(); ++Index)
		{
			if (Index < Rule.size() && Rule[Index] == '\\' && Index + 1 < Rule.size())
			{
				Token.push_back(Rule[++Index]);
			}
			else if (Index < Rule.size() && Rule[Index] == '$' && Index + 1 < Rule.size() && Rule[Index + 1] == '$')
			{
				Token.push_back('$');
				++Index;
			}
			else if (Index == Rule.size() || std::isspace(static_cast<unsigned char>(Rule[Index])))
			{
				if (!Token.empty())
				{
					Result.push_back(Path::ResolvePath(WorkingDirectory, Token));
					Token.clear();
				}
			}
			else
			{
				Token.push_back(Rule[Index]);
			}
		}
	}
	return Result;
}
} // namespace Mod::BuildTool
