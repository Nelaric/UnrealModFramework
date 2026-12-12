// Copyright (c) 2026 Nelaric Contributors
#include "ExportNames.h"

#include "Analysis/Declarations/Files/DiagnosticLocation.h"
#include "Analysis/Declarations/Files/TextFile.h"
#include "Analysis/Declarations/Generation/APIExport.h"
#include "Analysis/Declarations/Generation/ExportNameRules.h"
#include "Analysis/Declarations/Generation/ExportRedirects.h"
#include "Analysis/Declarations/Metadata/FunctionRedirect.h"
#include "Analysis/Declarations/Metadata/MetadataField.h"
#include "Analysis/Declarations/Metadata/MetadataValue.h"
#include "Analysis/Declarations/Scan/ExportMacro.h"
#include "Analysis/Declarations/Scan/Lexer.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace Mod::HeaderTool
{
using RedirectsByTarget = std::multimap<std::string, const FunctionRedirect*>;

void ExportNames::AssignExportNames(GenerationModel& Model, const MetadataOptions& Options)
{
	struct OverloadSet
	{
		std::size_t Count = 0;
		std::size_t Explicit = 0;
	};
	std::map<std::pair<std::string, std::string>, OverloadSet> Overloads;
	for (const auto& API : Model.APIs)
	{
		if (!API.bFullViewMember)
		{
			auto& Group = Overloads[{API.Owner, API.Name}];
			++Group.Count;
			Group.Explicit += !API.bClassMember;
		}
	}
	std::map<std::string, RedirectsByTarget> TargetsByOwner;
	std::vector<APIExport> Aliases;
	for (auto& API : Model.APIs)
	{
		API.NameLocation =
		    DiagnosticLocation::FormatDiagnosticLocation(API.Macro.File, API.Macro.Line, API.Macro.Column);
		API.ExportName = API.Name;
		if (API.bFullViewMember)
		{
			continue;
		}
		const auto& Type = Model.Types.at(API.Owner);
		// A previously published method keeps its ID when a class marker adds sibling overloads.
		const auto& Group = Overloads.at({API.Owner, API.Name});
		const bool bOverloaded = Group.Count > 1 && (API.bClassMember || Group.Explicit > 1);
		ExportNameRules::SetName(API, Type, API.Name, bOverloaded);
		const auto Names = std::find_if(API.Macro.Fields.begin(), API.Macro.Fields.end(),
		                                [](const auto& Field) { return Field.Name == "CompatibleNames"; });
		if (Names != API.Macro.Fields.end())
		{
			const auto Source = TextFile::ReadTextFile(API.Macro.File);
			const Detail::Lexer Locations(API.Macro.File, Source);
			for (const auto& Name : Names->Value.Items)
			{
				const auto [Line, Column] = Locations.Location(Name.Offset);
				ExportNameRules::AddAlias(Aliases, API, Type, Name.Text,
				                          DiagnosticLocation::FormatDiagnosticLocation(API.Macro.File, Line, Column));
			}
			continue;
		}
		const auto Owner = ExportRedirects::ReflectedOwner(Type);
		const auto [Targets, bNewOwner] = TargetsByOwner.try_emplace(API.Owner);
		if (bNewOwner)
		{
			Targets->second = ExportRedirects::CollectRedirects(Type, Owner, Options);
		}
		ExportRedirects::AddRedirectAliases(Aliases, API, Type, Owner, Targets->second);
	}
	Model.APIs.insert(Model.APIs.end(), std::make_move_iterator(Aliases.begin()),
	                  std::make_move_iterator(Aliases.end()));
}
} // namespace Mod::HeaderTool
