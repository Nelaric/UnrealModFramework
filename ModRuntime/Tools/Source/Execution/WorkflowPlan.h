// Copyright (c) 2026 Nelaric Contributors
/** @file WorkflowPlan.h
 * @brief Dependency scheduling and result ownership for native tools.
 * @details Part of ModTool's workflow execution.
 */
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
	/// Work that only uses the shared executor capacity.
	CPU,
	/// libclang translation units bounded by processor and memory capacity.
	TranslationUnit,
	/// Child compiler processes with their own concurrency limit.
	NativeCompiler,
	/// One UBT invocation at a time within the tool process.
	UnrealBuild
};

/** @brief Bounds concurrent units using processor count and available memory.
 * @return Maximum number of translation units allowed to hold resources.
 */
std::size_t TranslationUnitCapacity();

/** @brief Shared result slot associated with one producing task.
 * @par Lifetime
 * Add the producer as a dependency before using the slot from another
 * task, or read it after the workflow completes successfully.
 * @tparam Product Owned value published by the producing task.
 */
template <typename Product> class ArtifactRef
{
public:
	/** @brief Identifies the task that fills this result slot.
	 * @return Producer ID to include in a dependent task's inputs.
	 */
	TaskId Producer() const
	{
		return Task;
	}

	/** @brief Borrows the value once the producer has populated the slot.
	 * @return Reference valid while the populated slot remains alive.
	 */
	const Product& Get() const
	{
		return Value->value();
	}

	/** @brief Moves the value out of a populated slot. Use a single consumer.
	 * @return Owned value moved from the shared result slot.
	 */
	Product Take()
	{
		return std::move(Value->value());
	}

private:
	friend class WorkflowPlan;

	/** @brief Connects a producing task to its shared result slot.
	 * @param Task ID assigned to the producer by the enclosing plan.
	 * @param Value Storage shared with the task that will publish the result.
	 */
	ArtifactRef(TaskId Task, std::shared_ptr<std::optional<Product>> Value) : Task(Task), Value(std::move(Value))
	{
	}

	/// Plan-local ID used to declare dependencies on the producer.
	TaskId Task;
	/// Shared ownership keeps the result slot alive for its consumers.
	std::shared_ptr<std::optional<Product>> Value;
};

/// Executes a workflow operation once per run on an executor worker.
class Task
{
public:
	/// Releases resources owned by the task.
	virtual ~Task() = default;
	/// Signals task failure by throwing so dependent operations are skipped.
	virtual void Execute() = 0;
};

/// Runs an owned callable in the current tool process.
class InProcessTask final : public Task
{
public:
	/** @brief Takes ownership of a callable to run on an executor worker.
	 * @param Work Callable retained until the executor can start this task.
	 * @pre Work contains a callable.
	 */
	explicit InProcessTask(std::function<void()> Work);

	/// Invokes the stored callable and propagates a failure to the executor.
	void Execute() override;

private:
	/// Callable owned by this worker task.
	std::function<void()> Work;
};

/** @brief Produces the completed child process and its exit status.
 * @details The runner is borrowed. A returned nonzero exit status is a
 * product for the consumer to interpret as part of its command contract.
 */
class ProcessTask final : public Task
{
public:
	/// Builds the process request after its prerequisite tasks complete.
	using PrepareRequest = std::function<Platform::ProcessRequest()>;

	/** @brief Connects a child process request to a shared result slot.
	 * @param Request Callable that resolves the request from completed inputs.
	 * @param Result Storage that receives the completed child process result.
	 * @param Runner Borrowed process runner that outlives task execution.
	 */
	ProcessTask(PrepareRequest Request, std::shared_ptr<std::optional<Platform::ProcessResult>> Result,
	            const Platform::IProcessRunner& Runner);
	void Execute() override;

private:
	/// Deferred request builder that can read completed inputs.
	PrepareRequest Request;
	/// Shared slot for the child process exit status and captured streams.
	std::shared_ptr<std::optional<Platform::ProcessResult>> Result;
	/// Borrowed runner used for this child invocation.
	const Platform::IProcessRunner& Runner;
};

/** @brief Owns a directed workflow graph and its result slots.
 * @par Threading
 * Configure the graph before running it. Independent operations may
 * run concurrently, within the limits for their declared resources.
 */
class WorkflowPlan
{
public:
	/// Creates an empty workflow graph with no scheduled tasks.
	WorkflowPlan() = default;
	/// Copying is disabled so task nodes retain one owning graph.
	WorkflowPlan(const WorkflowPlan&) = delete;
	WorkflowPlan& operator=(const WorkflowPlan&) = delete;

	/** @brief Adds a value-producing operation to the configured graph.
	 * @tparam Operation Invocable that returns an owned value.
	 * @param Work Operation retained until this task can execute.
	 * @param Inputs IDs of earlier tasks whose results are needed.
	 * @param Resource Limit applied by the executor.
	 * @return The result slot used to declare or consume the dependency.
	 */
	template <std::invocable Operation>
	auto Add(Operation Work, std::vector<TaskId> Inputs = {}, TaskResource Resource = TaskResource::CPU)
	{
		using Product = std::invoke_result_t<Operation&>;
		static_assert(!std::is_void_v<Product> && !std::is_reference_v<Product>);
		auto Value = std::make_shared<std::optional<Product>>();
		auto Produce = [Work = std::move(Work), Value]() mutable { Value->emplace(std::invoke(Work)); };
		std::function<void()> Execute;
		if constexpr (std::is_copy_constructible_v<Operation>)
		{
			Execute = std::move(Produce);
		}
		else
		{
			// C++20 std::function requires a copyable target. Keep move-only work in shared storage.
			Execute = [Produce = std::make_shared<decltype(Produce)>(std::move(Produce))] { (*Produce)(); };
		}
		const auto Producer = Append(std::make_unique<InProcessTask>(std::move(Execute)), std::move(Inputs), Resource);
		return ArtifactRef<Product>(Producer, std::move(Value));
	}

	/** @brief Adds a child process whose request is prepared after inputs.
	 * @param Request Callable that uses the completed predecessor products.
	 * @param Inputs IDs of earlier tasks providing required data.
	 * @param Resource Limit applied while the process task is active.
	 * @param Runner Process runner that must outlive the plan execution.
	 * @return The child process result slot.
	 */
	ArtifactRef<Platform::ProcessResult>
	AddProcess(ProcessTask::PrepareRequest Request, std::vector<TaskId> Inputs, TaskResource Resource,
	           const Platform::IProcessRunner& Runner = Platform::NativeProcessRunner());
	/** @brief Runs and waits for the configured workflow.
	 * @details A task exception skips dependent work. Independent tasks can
	 * finish. Rethrows the first stored exception in task order after that.
	 */
	void Run();

private:
	/// Provides node support for ModTool's workflow execution.
	struct Node
	{
		/// Owned operation released with the node.
		std::unique_ptr<Task> Operation;
		/// Collection of inputs tracked by the node.
		std::vector<TaskId> Inputs;
		/// Records the resource selected for the node.
		TaskResource Resource;
	};

	/** @brief Appends the operation for the workflow plan.
	 * @param Operation Operation requested for this call or registration.
	 * @param Inputs Inputs supplied for the current operation.
	 * @param Resource Resource supplied for the current operation.
	 * @return Task ID result for append.
	 */
	TaskId Append(std::unique_ptr<Task> Operation, std::vector<TaskId> Inputs, TaskResource Resource);

	/// Collection of nodes tracked by the workflow plan.
	std::vector<Node> Nodes;
};

/** @brief Collects independent task products in index order.
 * @details Concurrent invocations share Work. A single invocation runs
 * on the caller's thread without scheduling a graph.
 * @param Count Count supplied for the current operation.
 * @param Resource Resource supplied for the current operation.
 * @param Work Work supplied for the current operation.
 * @tparam Operation Operation type or value selected by the caller.
 * @return Computed result for tasks.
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
