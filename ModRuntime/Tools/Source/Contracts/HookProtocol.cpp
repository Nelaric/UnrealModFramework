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
	if (!Document.is_object() || Document.value("format", "") != "UMF.HookSourceRequest" ||
	    !Document.contains("schemaVersion") || !Document.at("schemaVersion").is_number_integer() ||
	    Document.at("schemaVersion") != 0)
	{
		throw std::runtime_error("Expected a UMF.HookSourceRequest v0 document.");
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
