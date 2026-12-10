// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "Host/ProcessRunner.h"

#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace Mod::Tools
{
using TaskId = std::size_t;

enum class TaskResource
{
	CPU,
	TranslationUnit,
	NativeCompiler,
	UnrealBuild
};

std::size_t TranslationUnitCapacity();

template <typename Product> class ArtifactRef
{
public:
	TaskId Producer() const
	{
		return Task;
	}

	const Product& Get() const
	{
		return Value->value();
	}

	Product Take()
	{
		return std::move(Value->value());
	}

private:
	friend class WorkflowPlan;

	ArtifactRef(TaskId Task, std::shared_ptr<std::optional<Product>> Value) : Task(Task), Value(std::move(Value))
	{
	}

	TaskId Task;
	std::shared_ptr<std::optional<Product>> Value;
};

class Task
{
public:
	virtual ~Task() = default;
	virtual void Execute() = 0;
};

template <typename Operation> class InProcessTask final : public Task
{
public:
	explicit InProcessTask(Operation Work) : Work(std::move(Work))
	{
	}

	void Execute() override
	{
		std::invoke(Work);
	}

private:
	Operation Work;
};

/// A completed process is the product of this task, including its exit status.
class ProcessTask final : public Task
{
public:
	using PrepareRequest = std::function<Platform::ProcessRequest()>;

	ProcessTask(PrepareRequest Request, std::shared_ptr<std::optional<Platform::ProcessResult>> Result,
	            const Platform::IProcessRunner& Runner);
	void Execute() override;

private:
	PrepareRequest Request;
	std::shared_ptr<std::optional<Platform::ProcessResult>> Result;
	const Platform::IProcessRunner& Runner;
};

/// The workflow owns its dependency graph and result slots. The executor only
/// schedules operations whose predecessors have made their results available.
class WorkflowPlan
{
public:
	WorkflowPlan() = default;
	WorkflowPlan(const WorkflowPlan&) = delete;
	WorkflowPlan& operator=(const WorkflowPlan&) = delete;

	template <std::invocable Operation>
	auto Add(Operation Work, std::vector<TaskId> Inputs = {}, TaskResource Resource = TaskResource::CPU)
	{
		using Product = std::invoke_result_t<Operation&>;
		static_assert(!std::is_void_v<Product> && !std::is_reference_v<Product>);
		auto Value = std::make_shared<std::optional<Product>>();
		auto Produce = [Work = std::move(Work), Value]() mutable { Value->emplace(std::invoke(Work)); };
		const auto Producer =
		    Append(std::make_unique<InProcessTask<decltype(Produce)>>(std::move(Produce)), std::move(Inputs), Resource);
		return ArtifactRef<Product>(Producer, std::move(Value));
	}

	ArtifactRef<Platform::ProcessResult>
	AddProcess(ProcessTask::PrepareRequest Request, std::vector<TaskId> Inputs, TaskResource Resource,
	           const Platform::IProcessRunner& Runner = Platform::NativeProcessRunner());
	void Run();

private:
	struct Node
	{
		std::unique_ptr<Task> Operation;
		std::vector<TaskId> Inputs;
		TaskResource Resource;
	};

	TaskId Append(std::unique_ptr<Task> Operation, std::vector<TaskId> Inputs, TaskResource Resource);

	std::vector<Node> Nodes;
};

/// Runs independent value-producing operations and returns them in input order.
template <typename Operation> auto CollectTasks(std::size_t Count, TaskResource Resource, Operation Work)
{
	using Product = std::invoke_result_t<const Operation&, std::size_t>;
	std::vector<Product> Result;
	Result.reserve(Count);
	if (Count < 2)
	{
		if (Count != 0)
		{
			Result.push_back(std::invoke(std::as_const(Work), std::size_t{0}));
		}
		return Result;
	}
	WorkflowPlan Plan;
	std::vector<ArtifactRef<Product>> Outputs;
	Outputs.reserve(Count);
	for (std::size_t Index = 0; Index < Count; ++Index)
	{
		Outputs.push_back(Plan.Add([&, Index] { return std::invoke(std::as_const(Work), Index); }, {}, Resource));
	}
	Plan.Run();
	for (auto& Output : Outputs)
	{
		Result.push_back(Output.Take());
	}
	return Result;
}
} // namespace Mod::Tools
