// Copyright (c) 2026 Nelaric Contributors
/** @file EditorBranches.h
 * @brief Tracks editor-only preprocessing branches during source scans.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/// Implements internal declaration scanning and analysis.
namespace Mod::HeaderTool::Detail
{
/// Tracks which lexical branches are guarded by Editor-only conditions.
class EditorBranches
{
public:
	/** @brief Reports whether the current value is editor only.
	 * @return True when the editor only condition holds.
	 */
	bool IsEditorOnly() const
	{
		return !Groups.empty() && Groups.back().bEditorOnly;
	}

	/** @brief Reads the directive used by the editor branches.
	 * @param Name Name supplied for the current operation.
	 * @param Condition Condition supplied for the current operation.
	 */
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
	/** @brief Returns the evaluate editor guard associated with the editor
	 * branches.
	 * @param Condition Condition supplied for the current operation.
	 * @return The evaluate editor guard, if available.
	 */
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

	/// Provides group support for the lexical export scan.
	struct Group
	{
		/// Flag consulted when handling parent editor only in the group.
		bool bParentEditorOnly;
		/// Flag consulted when handling editor only in the group.
		bool bEditorOnly = false;
		/// Flag consulted when handling game branch covered in the group.
		bool bGameBranchCovered = false;
	};
	/// Collection of groups tracked by the editor branches.
	std::vector<Group> Groups;
};
} // namespace Mod::HeaderTool::Detail
