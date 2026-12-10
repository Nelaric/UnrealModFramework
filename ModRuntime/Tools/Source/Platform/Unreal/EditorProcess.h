// Copyright (c) 2026 Nelaric Contributors
/** @file EditorProcess.h
 * @brief Adapts process execution for Editor-driven native builds.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace Mod::BuildTool
{
/// Tracks a specific Editor without owning its lifetime.
class EditorProcess
{
public:
	/** @brief Opens the original Editor and checks that it is the expected
	 * executable.
	 * @param Pid Pid supplied for the current operation.
	 * @param Executable Executable supplied for the current operation.
	 */
	EditorProcess(std::uint32_t Pid, const std::filesystem::path& Executable);
	/// Releases resources owned by the editor process.
	~EditorProcess();
	/// Initializes an editor process for the native host tools.
	EditorProcess(const EditorProcess&) = delete;
	/** @brief Assigns the state of another editor process.
	 * @return Reference to the operator.
	 */
	EditorProcess& operator=(const EditorProcess&) = delete;

	/** @brief Checks the original process identity, including after PID reuse.
	 * @return True when the running condition holds.
	 */
	bool IsRunning() const;
	/** @brief Starts a visible Editor for the existing SDK task.
	 * @param TaskDirectory Supplies the resume ID and restarted Editor log.
	 * @return PID of the launched process. On POSIX the executable image
	 * must become visible before the launch deadline.
	 * @param Executable Executable supplied for the current operation.
	 * @param Project Unreal project used as the input scope for the operation.
	 * @param Configuration Unreal build configuration used to select artifacts.
	 * @param Flags Flags supplied for the current operation.
	 */
	static std::uint32_t Launch(const std::filesystem::path& Executable, const std::filesystem::path& Project,
	                            const std::string& Configuration, const std::filesystem::path& TaskDirectory,
	                            const std::vector<std::string>& Flags);
	/** @brief Rejects another Editor using this project's binaries.
	 * @param Executable Executable supplied for the current operation.
	 * @param Modules Modules supplied for the current operation.
	 */
	static void RequireAvailable(const std::filesystem::path& Executable, const nlohmann::json& Modules);
	/** @brief Checks whether Unreal's Live Coding session owns this Editor image.
	 * @param Executable Executable supplied for the current operation.
	 * @return True when the live coding active condition holds.
	 */
	static bool IsLiveCodingActive(const std::filesystem::path& Executable);

private:
	/// Records the pid selected for the editor process.
	std::uint32_t Pid;
	/// Records the handle selected for the editor process.
	std::intptr_t Handle = 0;
	/// Records the start identity selected for the editor process.
	std::string StartIdentity;
};
} // namespace Mod::BuildTool
