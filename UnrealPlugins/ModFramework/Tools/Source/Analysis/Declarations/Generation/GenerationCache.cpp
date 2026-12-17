// Copyright (c) 2026 Nelaric Contributors
#include "GenerationCache.h"

#include "Common/Hash/Hash.h"
#include "Host/Files/File.h"
#include "Host/Files/Path.h"

#include <chrono>
#include <nlohmann/json.hpp>
#include <sstream>

namespace Mod::HeaderTool
{
namespace
{
constexpr const char* Format = "UMF.GenerationCache";

/// Returns the digest that combines every recorded input digest.
std::string Combine(const std::map<std::string, std::string, std::less<>>& Digests)
{
	std::ostringstream Lines;
	for (const auto& [Input, Digest] : Digests)
	{
		Lines << Input << ':' << Digest << '\n';
	}
	return BuildTool::Hash::HashBytes(Lines.str());
}
} // namespace

GenerationCache::GenerationCache(fs::path Stamp) : Store(std::move(Stamp))
{
	try
	{
		if (!fs::is_regular_file(BuildTool::Path::FileSystemPath(Store)))
		{
			return;
		}
		const auto Document = nlohmann::json::parse(BuildTool::File::ReadFile(Store));
		if (Document.value("format", "") != Format || Document.value("schemaVersion", -1) != 0)
		{
			return;
		}
		for (const auto& [Input, Value] : Document.at("entries").items())
		{
			Entries.emplace(Input, Entry{Value.at("size").get<std::int64_t>(), Value.at("mtime").get<std::int64_t>(),
			                              Value.at("hash").get<std::string>()});
		}
		// Entries must predate the stamp, so an edit inside the same timestamp
		// tick as the previous save still forces a new digest.
		const auto Margin =
		    std::chrono::duration_cast<fs::file_time_type::duration>(std::chrono::seconds(2)).count();
		TrustedBefore =
		    fs::last_write_time(BuildTool::Path::FileSystemPath(Store)).time_since_epoch().count() - Margin;
	}
	catch (const std::exception&)
	{
		Entries.clear();
		TrustedBefore = 0;
	}
}

std::string GenerationCache::Digest(const fs::path& Input)
{
	const auto File = BuildTool::Path::FileSystemPath(Input);
	std::error_code Error;
	const auto Bytes = fs::file_size(File, Error);
	if (Error)
	{
		throw std::runtime_error("Generation input is not readable: " + BuildTool::Path::PathToUtf8(Input));
	}
	const auto Size = static_cast<std::int64_t>(Bytes);
	const auto Mtime = fs::last_write_time(File).time_since_epoch().count();
	const auto Key = BuildTool::Path::ComparisonKey(Input);
	if (const auto It = Entries.find(Key);
	    It != Entries.end() && It->second.Size == Size && It->second.Mtime == Mtime && Mtime < TrustedBefore)
	{
		return It->second.Hash;
	}
	const auto Hash = BuildTool::Hash::HashFile(Input);
	Entries.insert_or_assign(Key, Entry{Size, Mtime, Hash});
	bDirty = true;
	return Hash;
}

bool GenerationCache::Matches(const std::set<fs::path>& Inputs)
{
	Current.clear();
	for (const auto& Input : Inputs)
	{
		Current.emplace(BuildTool::Path::ComparisonKey(Input), Digest(Input));
	}
	std::error_code Error;
	if (!fs::is_regular_file(BuildTool::Path::FileSystemPath(Store), Error))
	{
		return false;
	}
	try
	{
		const auto Document = nlohmann::json::parse(BuildTool::File::ReadFile(Store));
		const auto Stored = Document.value("digest", "");
		const auto Computed = Combine(Current);
		// A rewritten key form or a new input set must be persisted even when every
		// entry was trusted from the previous stamp.
		bDirty = bDirty || Stored != Computed;
		return Stored == Computed;
	}
	catch (const std::exception&)
	{
		return false;
	}
}

void GenerationCache::Save()
{
	if (!bDirty)
	{
		return;
	}
	nlohmann::json Document = {{"format", Format}, {"schemaVersion", 0}, {"entries", nlohmann::json::object()}};
	for (const auto& [Input, Digest] : Current)
	{
		const auto& Value = Entries.at(Input);
		Document["entries"][Input] = {{"size", Value.Size}, {"mtime", Value.Mtime}, {"hash", Value.Hash}};
	}
	Document["digest"] = Combine(Current);
	fs::create_directories(BuildTool::Path::FileSystemPath(Store.parent_path()));
	BuildTool::File::WriteFileAtomically(Store, Document.dump() + '\n');
	bDirty = false;
}
} // namespace Mod::HeaderTool
