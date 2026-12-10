// Copyright (c) 2026 Nelaric Contributors
#include "HookProtocol.h"

#include "Host/Files/Path.h"

#include <nlohmann/json.hpp>
#include <stdexcept>
#include <utility>

namespace Mod::Tools::HookProtocol
{
using BuildTool::Path;
using Json = nlohmann::json;

HookSourceRequest ReadRequest(const Json& Document)
{
	if (Document.value("format", "") != "UMF.HookSourceRequest" || Document.value("schemaVersion", 0) != 1)
	{
		throw std::runtime_error("Expected a UMF.HookSourceRequest v1 document.");
	}
	HookSourceRequest Result;
	Result.CompilationDatabase = Path::PathFromUtf8(Document.at("compilationDatabase").get<std::string>());
	Result.ClangLibrary = Path::PathFromUtf8(Document.at("libclang").get<std::string>());
	Result.ResourceDirectory = Path::PathFromUtf8(Document.at("resourceDirectory").get<std::string>());
	Result.AnalysisArguments = Document.at("analysisArguments").get<std::vector<std::string>>();
	Result.bStockSourceCopies = Document.value("stockSourceCopies", false);
	Result.ProjectRoot = Path::PathFromUtf8(Document.value("projectRoot", std::string{}));
	Result.Target = Document.value("target", std::string{});
	for (const auto& Module : Document.at("modules"))
	{
		HookModuleRequest Input{Module.at("owner").get<std::string>(), std::nullopt,
		                        Module.at("sources").get<std::vector<std::string>>(),
		                        Module.at("dispatchers").get<std::map<std::string, std::string>>()};
		if (Module.contains("root"))
		{
			Input.Root = Path::PathFromUtf8(Module.at("root").get<std::string>());
		}
		Result.Modules.push_back(std::move(Input));
	}
	return Result;
}

Json WriteRequest(const HookSourceRequest& Request)
{
	Json Modules = Json::array();
	for (const auto& Module : Request.Modules)
	{
		Json Input{{"owner", Module.Owner}, {"sources", Module.Sources}, {"dispatchers", Module.Dispatchers}};
		if (Module.Root)
		{
			Input["root"] = Path::PathToUtf8(*Module.Root);
		}
		Modules.push_back(std::move(Input));
	}
	return {{"format", "UMF.HookSourceRequest"},
	        {"schemaVersion", 1},
	        {"compilationDatabase", Path::PathToUtf8(Request.CompilationDatabase)},
	        {"target", Request.Target},
	        {"projectRoot", Path::PathToUtf8(Request.ProjectRoot)},
	        {"libclang", Path::PathToUtf8(Request.ClangLibrary)},
	        {"resourceDirectory", Path::PathToUtf8(Request.ResourceDirectory)},
	        {"analysisArguments", Request.AnalysisArguments},
	        {"stockSourceCopies", Request.bStockSourceCopies},
	        {"modules", std::move(Modules)}};
}

std::vector<HookSourceResult> ReadResults(const Json& Document, bool bValidateOnly)
{
	std::vector<HookSourceResult> Results;
	for (const auto& Record : Document)
	{
		HookSourceResult Result{Record.at("owner").get<std::string>(),
		                        Record.at("source").get<std::string>(),
		                        {},
		                        std::nullopt,
		                        std::nullopt};
		if (Record.contains("code"))
		{
			Result.Code = Record.at("code").get<std::string>();
		}
		if (!bValidateOnly || Record.contains("original"))
		{
			Result.Original = Record.at("original").get<std::string>();
		}
		if (Record.contains("header"))
		{
			Result.Header = Record.at("header").get<bool>();
		}
		Results.push_back(std::move(Result));
	}
	return Results;
}

Json WriteResults(const std::vector<HookSourceResult>& Results)
{
	Json Document = Json::array();
	for (const auto& Result : Results)
	{
		Json Record{{"owner", Result.Owner}, {"source", Result.Source}, {"original", Result.Original}};
		if (Result.Code)
		{
			Record["code"] = *Result.Code;
		}
		if (Result.Header)
		{
			Record["header"] = *Result.Header;
		}
		Document.push_back(std::move(Record));
	}
	return Document;
}
} // namespace Mod::Tools::HookProtocol
