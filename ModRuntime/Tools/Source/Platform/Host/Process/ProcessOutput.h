// Copyright (c) 2026 Nelaric Contributors
/** @file ProcessOutput.h
 * @brief Collects stdout and stderr from native child processes.
 * @details Part of ModTool's platform adapters.
 */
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
	/// Initializes a process output for the native host tools.
	ProcessOutput(const ProcessOutput&) = delete;
	/** @brief Assigns the state of another process output.
	 * @return Reference to the operator.
	 */
	ProcessOutput& operator=(const ProcessOutput&) = delete;

#ifdef _WIN32
	/** @brief Returns the handle associated with the process output.
	 * @param Diagnostics Diagnostics supplied for the current operation.
	 * @return Handle result for handle.
	 */
	HANDLE GetHandle(HANDLE Diagnostics) const;
#else
	/** @brief Returns the redirect in child associated with the process output.
	 * @return Whether the process output accepted the requested operation.
	 */
	bool RedirectInChild() const;
#endif

private:
#ifdef _WIN32
	/// Stores the handle used by the process output.
	Handle Output;
#else
	/// Filesystem location for output used by the process output.
	std::filesystem::path Output;
#endif
};
} // namespace Mod::BuildTool
