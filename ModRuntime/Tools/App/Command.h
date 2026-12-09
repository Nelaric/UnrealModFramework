// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace Mod::Tools
{
class ICommand
{
public:
	virtual ~ICommand() = default;
	virtual int Invoke(const std::vector<std::string>& Arguments) const = 0;
};

template <typename Operation> class QueryCommand final : public ICommand
{
public:
	int Invoke(const std::vector<std::string>& Arguments) const override
	{
		return Operation::Query(Arguments);
	}
};

template <typename Workflow> class WorkflowCommand final : public ICommand
{
public:
	int Invoke(const std::vector<std::string>& Arguments) const override
	{
		return Workflow::RunCommandLine(Arguments);
	}
};
} // namespace Mod::Tools
