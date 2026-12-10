// Copyright (c) 2026 Nelaric Contributors
/** @file Command.h */
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace Mod::Tools
{
/// Execution contract for commands registered by the application.
class ICommand
{
public:
	virtual ~ICommand() = default;
	/// Runs a group command with its executable name at argument index zero.
	virtual int Invoke(const std::vector<std::string>& Arguments) const = 0;
};

/// Adapts a command implemented by a static query operation.
template <typename Operation> class QueryCommand final : public ICommand
{
public:
	int Invoke(const std::vector<std::string>& Arguments) const override
	{
		return Operation::Query(Arguments);
	}
};

/// Adapts a tool's workflow entry point to application dispatch.
template <typename Workflow> class WorkflowCommand final : public ICommand
{
public:
	int Invoke(const std::vector<std::string>& Arguments) const override
	{
		return Workflow::RunCommandLine(Arguments);
	}
};
} // namespace Mod::Tools
