// Copyright (c) 2026 Nelaric Contributors
/** @file HookSourceWriter.h
 * @brief Builds source replacements for matched Hook declarations.
 * @details Part of ModTool's Hook analysis.
 */
#pragma once

#include "Contracts/HookSource.h"

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace Mod::SourceTool
{
/// Renders C++ source replacements for matched Hook sites.
namespace HookSourceWriter
{
/// A host-only insertion at an original byte offset, prior to any Hook edits.
struct HeaderInsertion
{
	/// Original byte offset and expected preceding class delimiter anchor.
	std::size_t Offset;
	/// Original byte at Offset, used to reject stale offsets before writing.
	char Anchor;
	/// Text inserted before the anchor, or after it when bAfter is set.
	std::string Text;
	/// Qualified method and location used for diagnostics.
	std::string Origin;
	/// Insert after the anchor, preserving the original delimiter.
	bool bAfter;
};

/// Owned edits grouped by owning module and canonical header path.
using HeaderInsertions = std::map<std::string, std::map<std::filesystem::path, std::vector<HeaderInsertion>>>;

/** @brief Analyzes sources in parallel and merges their results by module.
 * @param Request Selected source inputs and bindings for this run.
 * @param bValidateOnly Check bindings without producing rewritten code.
 * @param Headers Additional edits borrowed until the synchronous merge
 * finishes. Validation ignores these edits.
 * @return Owned source copies.
 * @failure Stale or overlapping edits throw before any file is published.
 */
std::vector<Tools::HookSourceResult> Analyze(const Tools::HookSourceRequest& Request, bool bValidateOnly,
                                             const HeaderInsertions& Headers = {});
/** @brief Reads a versioned source request and writes its result JSON to
 * stdout.
 * @param RequestFile Location used for the request.
 * @param bValidateOnly Whether to analyze the inputs without emitting
 * replacements.
 */
void Rewrite(const std::filesystem::path& RequestFile, bool bValidateOnly);
} // namespace HookSourceWriter
} // namespace Mod::SourceTool
