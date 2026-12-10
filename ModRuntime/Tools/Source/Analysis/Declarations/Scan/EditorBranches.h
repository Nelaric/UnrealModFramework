// Copyright (c) 2026 Nelaric Contributors
/** @file EditorBranches.h */
#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::HeaderTool::Detail
{
/// Tracks which lexical branches are guarded by Editor-only conditions.
class EditorBranches
{
public:
	bool IsEditorOnly() const
	{
		return !Groups.empty() && Groups.back().bEditorOnly;
	}

	void ReadDirective(std::string_view Name, std::span<const std::string> Condition)
	{
		if (Name == "endif")
		{
			if (!Groups.empty())
			{
				Groups.pop_back();
			}
			return;
		}
		if (Name == "if" || Name == "ifdef" || Name == "ifndef")
		{
			Groups.push_back({IsEditorOnly()});
		}
		else if (Groups.empty() || (Name != "elif" && Name != "elifdef" && Name != "elifndef" && Name != "else"))
		{
			return;
		}

		auto& Current = Groups.back();
		const auto GameCondition = Name == "if" || Name == "elif" ? EvaluateEditorGuard(Condition) : std::nullopt;
		Current.bEditorOnly = Current.bParentEditorOnly || Current.bGameBranchCovered || GameCondition == false;
		Current.bGameBranchCovered |= GameCondition == true;
	}

private:
	static std::optional<bool> EvaluateEditorGuard(std::span<const std::string> Condition)
	{
		// WITH_EDITOR is defined in both targets. Only its value distinguishes these branches.
		std::size_t Parentheses = 0;
		bool bNegated = false;
		while (!Condition.empty() && (Condition.front() == "(" || Condition.front() == "!"))
		{
			if (Condition.front() == "(")
			{
				++Parentheses;
			}
			else
			{
				bNegated = !bNegated;
			}
			Condition = Condition.subspan(1);
		}
		if (Condition.size() != Parentheses + 1 || Condition.front() != "WITH_EDITOR" ||
		    !std::ranges::all_of(Condition.subspan(1), [](const auto& Token) { return Token == ")"; }))
		{
			return std::nullopt;
		}
		return bNegated;
	}

	struct Group
	{
		bool bParentEditorOnly;
		bool bEditorOnly = false;
		bool bGameBranchCovered = false;
	};
	std::vector<Group> Groups;
};
} // namespace Mod::HeaderTool::Detail
