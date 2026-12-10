// Copyright (c) 2026 Nelaric Contributors
/** @file ResultOutput.h */
#pragma once

#include "Host/Files/File.h"

#include <exception>
#include <filesystem>
#include <iostream>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

/// Writes structured SDK command results for automation consumers.
class ResultOutput
{
public:
	/** @brief Reports an action failure to stderr and its result file.
	 * @param Output Result file, or empty for diagnostics only.
	 * @return 130 for a cancelled build, or 1 for any other failure.
	 */
	static int ReportFailure(const std::exception& Error, const fs::path& Output);
	/** @brief Executes an SDK action and delivers its JSON result.
	 * @param Output Destination replaced atomically, or empty to use stdout.
	 * @return Zero if the result was written, or a failure exit code.
	 */
	template <typename ActionType> static int ExecuteWithResult(const fs::path& Output, ActionType Action);
};

template <typename ActionType> int ResultOutput::ExecuteWithResult(const fs::path& Output, ActionType Action)
{
	try
	{
		const auto Result = Action();
		if (Output.empty())
		{
			std::cout << Result.dump(2) << '\n';
			return std::cout ? 0 : 1;
		}
		Mod::BuildTool::File::WriteFileAtomically(Output, Result.dump(2) + "\n");
		return 0;
	}
	catch (const std::exception& Error)
	{
		return ReportFailure(Error, Output);
	}
}
} // namespace Mod::SDKTool
