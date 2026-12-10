// Copyright (c) 2026 Nelaric Contributors
/** @file EditorProcess.h */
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
	/// Opens the original Editor and checks that it is the expected executable.
	EditorProcess(std::uint32_t Pid, const std::filesystem::path& Executable);
	~EditorProcess();
	EditorProcess(const EditorProcess&) = delete;
	EditorProcess& operator=(const EditorProcess&) = delete;

	/// Checks the original process identity, including after PID reuse.
	bool IsRunning() const;
	/** @brief Starts a visible Editor for the existing SDK task.
	 * @param TaskDirectory Supplies the resume ID and restarted Editor log.
	 * @return PID of the launched process. On POSIX the executable image
	 * must become visible before the launch deadline.
	 */
	static std::uint32_t Launch(const std::filesystem::path& Executable, const std::filesystem::path& Project,
	                            const std::string& Configuration, const std::filesystem::path& TaskDirectory,
	                            const std::vector<std::string>& Flags);
	/// Rejects another Editor using this project's binaries.
	static void RequireAvailable(const std::filesystem::path& Executable, const nlohmann::json& Modules);
	/// Checks whether Unreal's Live Coding session owns this Editor image.
	static bool IsLiveCodingActive(const std::filesystem::path& Executable);

private:
	std::uint32_t Pid;
	std::intptr_t Handle = 0;
	std::string StartIdentity;
};
} // namespace Mod::BuildTool
