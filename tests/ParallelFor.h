#pragma once

#ifndef NOMINMAX
#	define NOMINMAX
#endif
#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <thread>
#include <vector>

// hardware_concurrency ignores the affinity that caps a background run.
inline unsigned ParallelThreadCount()
{
	DWORD_PTR process = 0;
	DWORD_PTR system = 0;
	GetProcessAffinityMask(GetCurrentProcess(), &process, &system);
	return std::max(static_cast<unsigned>(std::popcount(process)), 1u);
}

// Runs a_body(index) for every index in [0, a_count) across worker threads.
template <class Body>
void ParallelFor(std::size_t a_count, Body&& a_body)
{
	std::atomic_size_t next = 0;
	const auto threadCount = ParallelThreadCount();
	std::vector<std::jthread> workers;
	for (unsigned i = 0; i < threadCount; ++i) {
		workers.emplace_back([&] {
			for (auto index = next.fetch_add(1); index < a_count; index = next.fetch_add(1))
				a_body(index);
		});
	}
}
