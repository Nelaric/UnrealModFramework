// Copyright (c) 2026 Nelaric Contributors
/** @file TimedBuildProgress.h */
#pragma once

#include "BuildProgress.h"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace Mod::Tools
{
/// Reports elapsed time while the current build activity is blocked inside a synchronous call.
class TimedBuildProgress
{
public:
	TimedBuildProgress(std::string_view Tool, std::size_t Total)
	    : Progress(Tool, Total), Reporter([this] { ReportElapsed(); })
	{
	}

	~TimedBuildProgress()
	{
		{
			const std::lock_guard Lock(Mutex);
			bFinished = true;
		}
		Changed.notify_one();
		Reporter.join();
	}

	void Advance(std::string Action)
	{
		const std::lock_guard Lock(Mutex);
		SetAction(std::move(Action));
		Progress.Advance(CurrentAction);
	}

	void Update(std::string Action)
	{
		const std::lock_guard Lock(Mutex);
		SetAction(std::move(Action));
		Progress.Report(CurrentAction);
	}

private:
	using Clock = std::chrono::steady_clock;
	static constexpr std::chrono::seconds Interval{15};

	void SetAction(std::string Action)
	{
		CurrentAction = std::move(Action);
		Started = Clock::now();
		NextReport = Started + Interval;
		Changed.notify_one();
	}

	void ReportElapsed()
	{
		std::unique_lock Lock(Mutex);
		while (!bFinished)
		{
			const auto Deadline = NextReport;
			if (Changed.wait_until(Lock, Deadline, [&] { return bFinished || NextReport != Deadline; }))
			{
				continue;
			}
			const auto Now = Clock::now();
			NextReport = Now + Interval;
			if (!CurrentAction.empty())
			{
				const auto Elapsed = std::chrono::duration_cast<std::chrono::seconds>(Now - Started).count();
				Progress.Report(CurrentAction + " (still running, " + std::to_string(Elapsed) + " s elapsed)");
			}
		}
	}

	BuildProgress Progress;
	std::mutex Mutex;
	std::condition_variable Changed;
	std::string CurrentAction;
	Clock::time_point Started;
	Clock::time_point NextReport = Clock::now() + Interval;
	bool bFinished = false;
	std::thread Reporter;
};
} // namespace Mod::Tools
