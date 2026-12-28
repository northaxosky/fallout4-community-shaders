#pragma once

#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

namespace cs::util
{
	// Turns jobs into results on one low-priority thread, in order.
	template <class Job, class Result>
	class WorkerQueue
	{
	public:
		// a_setup runs on the thread and returns the callable for each job.
		template <class Setup>
		void Start(Setup&& a_setup)
		{
			Stop();
			_thread = std::jthread([this, setup = std::forward<Setup>(a_setup)](std::stop_token a_stop) mutable {
				SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
				auto process = setup();
				while (auto job = Next(a_stop)) {
					auto result = process(std::move(*job));
					const std::scoped_lock lock{ _mutex };
					_results.push_back(std::move(result));
				}
			});
		}

		// Waits for the running job, then forgets every job and result.
		void Stop() noexcept
		{
			if (_thread.joinable()) {
				_thread.request_stop();
				_thread.join();
			}
			_jobs.clear();
			_results.clear();
		}

		[[nodiscard]] bool IsRunning() const noexcept { return _thread.joinable(); }

		// Ignored while the thread is stopped.
		void Push(Job a_job)
		{
			if (!IsRunning())
				return;
			{
				const std::scoped_lock lock{ _mutex };
				_jobs.push_back(std::move(a_job));
			}
			_wake.notify_one();
		}

		// Drops the job unless the thread has begun it.
		void Cancel(const Job& a_job) noexcept
		{
			const std::scoped_lock lock{ _mutex };
			std::erase(_jobs, a_job);
		}

		// Every result since the last call.
		[[nodiscard]] std::vector<Result> TakeResults()
		{
			const std::scoped_lock lock{ _mutex };
			return std::exchange(_results, {});
		}

	private:
		// Empty once a stop is requested.
		[[nodiscard]] std::optional<Job> Next(const std::stop_token& a_stop)
		{
			std::unique_lock lock{ _mutex };
			_wake.wait(lock, a_stop, [this] { return !_jobs.empty(); });
			if (a_stop.stop_requested())
				return std::nullopt;
			std::optional<Job> job{ std::move(_jobs.front()) };
			_jobs.pop_front();
			return job;
		}

		std::mutex _mutex;
		std::condition_variable_any _wake;
		std::deque<Job> _jobs;
		std::vector<Result> _results;
		std::jthread _thread;
	};
}
