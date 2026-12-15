// Copyright (c) 2026 Nelaric Contributors
#include "WorkflowPlan.h"

#include "Host/Resources.h"

#include <taskflow/taskflow.hpp>

#include <algorithm>
#include <exception>
#include <stdexcept>

namespace Mod::Tools
{
namespace
{
tf::Executor& Executor()
{
	// One task may supervise a UBT build while workers prepare its independent inputs.
	static tf::Executor Value(Platform::AvailableProcessors() + 1);
	return Value;
}

tf::Semaphore* Permits(TaskResource Resource)
{
	switch (Resource)
	{
	case TaskResource::CPU:
		return nullptr;
	case TaskResource::TranslationUnit:
	{
		static tf::Semaphore Units(TranslationUnitCapacity());
		return &Units;
	}
	case TaskResource::NativeCompiler:
	{
		static tf::Semaphore Processes(TranslationUnitCapacity());
		return &Processes;
	}
	case TaskResource::UnrealBuild:
	{
		// UBT shares an engine-wide build mutex and budgets its own compiler actions.
		static tf::Semaphore Engine(1);
		return &Engine;
	}
	}
	return nullptr;
}
} // namespace

std::size_t TranslationUnitCapacity()
{
	constexpr std::uint64_t BytesPerTranslationUnit = 2ull * 1024 * 1024 * 1024;
	const auto ResidentUnits = std::max<std::uint64_t>(1, Platform::AvailableMemory() / BytesPerTranslationUnit);
	return static_cast<std::size_t>(std::min<std::uint64_t>(ResidentUnits, Platform::AvailableProcessors()));
}

InProcessTask::InProcessTask(std::function<void()> Work) : Work(std::move(Work))
{
}

void InProcessTask::Execute()
{
	Work();
}

ProcessTask::ProcessTask(PrepareRequest Request, std::shared_ptr<std::optional<Platform::ProcessResult>> Result,
                         const Platform::IProcessRunner& Runner)
    : Request(std::move(Request)), Result(std::move(Result)), Runner(Runner)
{
}

void ProcessTask::Execute()
{
	Result->emplace(Runner.Run(Request()));
}

ArtifactRef<Platform::ProcessResult> WorkflowPlan::AddProcess(ProcessTask::PrepareRequest Request,
                                                              std::vector<TaskId> Inputs, TaskResource Resource,
                                                              const Platform::IProcessRunner& Runner)
{
	auto Result = std::make_shared<std::optional<Platform::ProcessResult>>();
	const auto Producer =
	    Append(std::make_unique<ProcessTask>(std::move(Request), Result, Runner), std::move(Inputs), Resource);
	return ArtifactRef<Platform::ProcessResult>(Producer, std::move(Result));
}

TaskId WorkflowPlan::Append(std::unique_ptr<Task> Operation, std::vector<TaskId> Inputs, TaskResource Resource)
{
	const auto Id = Nodes.size();
	if (std::ranges::any_of(Inputs, [Id](TaskId Input) { return Input >= Id; }))
	{
		throw std::logic_error("A workflow dependency must identify an existing producer.");
	}
	std::ranges::sort(Inputs);
	Inputs.erase(std::unique(Inputs.begin(), Inputs.end()), Inputs.end());
	Nodes.push_back({std::move(Operation), std::move(Inputs), Resource});
	return Id;
}

void WorkflowPlan::Run()
{
	if (Nodes.empty())
	{
		return;
	}
	tf::Taskflow Flow;
	std::vector<tf::Task> Tasks;
	std::vector<std::exception_ptr> Failures(Nodes.size());
	// LOCKING: Each worker writes only its node's byte. Dependency edges
	// order reads of predecessor state after those writes.
	std::vector<unsigned char> Succeeded(Nodes.size());
	Tasks.reserve(Nodes.size());
	for (TaskId Id = 0; Id < Nodes.size(); ++Id)
	{
		const auto& Node = Nodes[Id];
		auto Entry = Flow.emplace(
		    [&, Id]
		    {
			    const auto& Work = Nodes[Id];
			    if (std::ranges::any_of(Work.Inputs, [&](TaskId Input) { return Succeeded[Input] == 0; }))
			    {
				    return;
			    }
			    try
			    {
				    Work.Operation->Execute();
				    Succeeded[Id] = 1;
			    }
			    catch (...)
			    {
				    // Keep the error until the graph joins so unrelated work can finish.
				    Failures[Id] = std::current_exception();
			    }
		    });
		if (auto* Limit = Permits(Node.Resource))
		{
			Entry.acquire(*Limit).release(*Limit);
		}
		for (const TaskId Input : Node.Inputs)
		{
			Tasks[Input].precede(Entry);
		}
		Tasks.push_back(Entry);
	}
	auto& Pool = Executor();
	// LOCKING: A nested plan on this executor joins cooperatively so its
	// caller can continue scheduling work while waiting for completion.
	if (Pool.this_worker_id() >= 0)
	{
		// A nested analysis can submit work from an executor worker. Cooperative
		// waiting lets that worker keep running ready nodes.
		Pool.corun(Flow);
	}
	else
	{
		Pool.run(Flow).get();
	}
	for (const auto& Failure : Failures)
	{
		if (Failure)
		{
			std::rethrow_exception(Failure);
		}
	}
}
} // namespace Mod::Tools
