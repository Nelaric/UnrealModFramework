// Copyright (c) 2026 Nelaric Contributors
/** @file ResultOutput.h
 * @brief Reports SDK command results to their selected destination.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include <exception>
#include <filesystem>
#include <functional>
#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
/// Writes structured SDK command results for automation consumers.
class ResultOutput
{
public:
	/** @brief Reports an action failure to stderr.
	 * @param Error Exception raised during command execution.
	 * @return 130 for a cancelled build, or 1 for any other failure.
	 */
	static int ReportFailure(const std::exception& Error);
	/** @brief Executes an SDK action and delivers its JSON result.
	 * @param Output Destination replaced atomically, or empty to use stdout.
	 * @param Action Callable producing the JSON result.
	 * @pre Action is callable without arguments.
	 * @failure Reports exceptions to stderr and to the result file when an
	 * output path is supplied.
	 * @return Zero if the result was written, or a failure exit code.
	 */
	static int ExecuteWithResult(const std::filesystem::path& Output, const std::function<nlohmann::json()>& Action);
};
} // namespace Mod::SDKTool
