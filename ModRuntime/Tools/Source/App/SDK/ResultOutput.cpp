// Copyright (c) 2026 Nelaric Contributors
#include "ResultOutput.h"

#include "Host/Files/File.h"

#include <iostream>
#include <string_view>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace
{
constexpr int CancelledExitCode = 130;
} // namespace

int ResultOutput::ReportFailure(const std::exception& Error)
{
	std::cerr << "ModTool sdk: error: " << Error.what() << '\n';
	return std::string_view(Error.what()) == "SDK build cancelled." ? CancelledExitCode : 1;
}

int ResultOutput::ExecuteWithResult(const fs::path& Output, const std::function<Json()>& Action)
{
	try
	{
		const Json Result = Action();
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
		const int Status = ReportFailure(Error);
		if (!Output.empty())
		{
			try
			{
				const Json Failure = {{"format", "UMF.SdkResult"},
				                      {"schemaVersion", 0},
				                      {"status", Status == CancelledExitCode ? "Cancelled" : "Failed"},
				                      {"message", Error.what()}};
				Mod::BuildTool::File::WriteFileAtomically(
				    Output, Failure.dump(2, ' ', false, Json::error_handler_t::replace) + "\n");
			}
			catch (const std::exception& WriteError)
			{
				std::cerr << "ModTool sdk: result: " << WriteError.what() << '\n';
			}
		}
		return Status;
	}
}
} // namespace Mod::SDKTool
