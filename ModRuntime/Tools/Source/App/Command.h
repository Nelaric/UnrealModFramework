// Copyright (c) 2026 Nelaric Contributors
/** @file Command.h */
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace Mod::Tools
{
/// Command adapter consuming a UTF-8 argument vector in argv order.
class ICommand
{
public:
	virtual ~ICommand() = default;
	/** @brief Runs the operation selected by the application.
	 * @param Arguments Tool name followed by command and command arguments.
	 * @return Process exit status to report to the command's caller.
	 */
	virtual int Invoke(const std::vector<std::string>& Arguments) const = 0;
};

/// Adapts a query that can run directly from its arguments.
template <typename Operation> class QueryCommand final : public ICommand
{
public:
	int Invoke(const std::vector<std::string>& Arguments) const override
	{
		return Operation::Query(Arguments);
	}
};

/// Adapts a command group that owns argument parsing and execution.
template <typename Workflow> class WorkflowCommand final : public ICommand
{
public:
	int Invoke(const std::vector<std::string>& Arguments) const override
	{
		return Workflow::RunCommandLine(Arguments);
	}
};
} // namespace Mod::Tools
