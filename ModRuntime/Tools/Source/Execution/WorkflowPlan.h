// Copyright (c) 2026 Nelaric Contributors
/** @file WorkflowPlan.h */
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
/// Identifies a producer within one workflow plan.
using TaskId = std::size_t;

/// Selects which shared concurrency limit applies to a task.
enum class TaskResource
{
	/// Runs within the executor's general worker limit.
	CPU,
	/// Uses the shared libclang parsing limit.
	TranslationUnit,
	/// Uses the separate native compiler process limit.
	NativeCompiler,
	/// Uses one process-wide permit for UBT supervision.
	UnrealBuild
};

/// Caps concurrent translation units using host memory and CPU capacity.
std::size_t TranslationUnitCapacity();

/// Shares a producer's result slot with the tasks that consume it.
template <typename Product> class ArtifactRef
{
public:
	TaskId Producer() const
	{
		return Task;
	}

	/// Borrows the value after its producer succeeds and before it is moved.
	const Product& Get() const
	{
		return Value->value();
	}

	/// Transfers the value to the caller after its final reader has finished.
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

/// Executes a workflow operation once per run on an executor worker.
class Task
{
public:
	virtual ~Task() = default;
	/// Signals task failure by throwing so dependent operations are skipped.
	virtual void Execute() = 0;
};

/// Runs an owned callable in the current tool process.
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

/**
 * @brief Owns a dependency graph and the values produced by its operations.
 * @note A node executes after all of its declared producers succeed.
 */
class WorkflowPlan
{
public:
	WorkflowPlan() = default;
	WorkflowPlan(const WorkflowPlan&) = delete;
	WorkflowPlan& operator=(const WorkflowPlan&) = delete;

	/**
	 * @brief Registers an operation that returns an owning value.
	 * @param Inputs Producer IDs from earlier nodes in this plan. Their
	 * completion makes the result slots safe for the operation to read.
	 */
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

	/**
	 * @brief Registers a process whose request is prepared after its
	 * dependencies.
	 * @pre The runner must outlive plan execution.
	 * @return The child result, including a nonzero exit status when available.
	 */
	ArtifactRef<Platform::ProcessResult>
	AddProcess(ProcessTask::PrepareRequest Request, std::vector<TaskId> Inputs, TaskResource Resource,
	           const Platform::IProcessRunner& Runner = Platform::NativeProcessRunner());
	/**
	 * @brief Runs ready tasks and waits for independent branches to finish.
	 * @pre Complete graph construction before calling this method. Use result
	 * slots only from dependent tasks or after the run returns.
	 * @note Rethrows the first failure in node order. Dependent tasks are
	 * skipped.
	 */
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

/**
 * @brief Runs independent operations and returns their results in input
 * order.
 * @pre Work must support concurrent calls for different indexes when Count
 * exceeds one.
 */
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
