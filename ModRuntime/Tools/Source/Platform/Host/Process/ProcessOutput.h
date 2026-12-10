// Copyright (c) 2026 Nelaric Contributors
/** @file ProcessOutput.h */
#pragma once

#include "Host/Process/Handle.h"

#include <filesystem>

namespace Mod::BuildTool
{
/// Routes child stdout to a new result file or inherited diagnostics.
class ProcessOutput
{
public:
	/** @brief Reopens process-wide stderr for the coordinator and children.
	 * @param Path Task log path, replaced if already present.
	 * @pre Reconfigure while other work is not using this diagnostic stream.
	 */
	static void RedirectDiagnostics(const std::filesystem::path& Path);

	/** @brief Prepares stdout redirection for one child.
	 * @param File New result file, or empty to join stderr. Existing files
	 * are protected from replacement by the child output stream.
	 */
	explicit ProcessOutput(const std::filesystem::path& File);
	ProcessOutput(const ProcessOutput&) = delete;
	ProcessOutput& operator=(const ProcessOutput&) = delete;

#ifdef _WIN32
	HANDLE GetHandle(HANDLE Diagnostics) const;
#else
	bool RedirectInChild() const;
#endif

private:
#ifdef _WIN32
	Handle Output;
#else
	std::filesystem::path Output;
#endif
};
} // namespace Mod::BuildTool
