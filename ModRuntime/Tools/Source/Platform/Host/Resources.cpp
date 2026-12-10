// Copyright (c) 2026 Nelaric Contributors
#include "Resources.h"

#include <algorithm>
#include <thread>

#ifdef _WIN32
#include <Windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#else
#include <unistd.h>
#endif

namespace Mod::Platform
{
std::size_t AvailableProcessors()
{
	return std::max(1u, std::thread::hardware_concurrency());
}

std::uint64_t AvailableMemory()
{
#ifdef _WIN32
	MEMORYSTATUSEX Status{};
	Status.dwLength = sizeof(Status);
	return GlobalMemoryStatusEx(&Status) ? Status.ullAvailPhys : 0;
#elif defined(__APPLE__)
	const auto Host = mach_host_self();
	vm_statistics64_data_t Stats{};
	mach_msg_type_number_t Count = HOST_VM_INFO64_COUNT;
	vm_size_t PageSize = 0;
	const bool bAvailable =
	    host_page_size(Host, &PageSize) == KERN_SUCCESS &&
	    host_statistics64(Host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&Stats), &Count) == KERN_SUCCESS;
	mach_port_deallocate(mach_task_self(), Host);
	return bAvailable ? std::uint64_t(PageSize) * (std::uint64_t(Stats.free_count) + Stats.inactive_count) : 0;
#else
	const auto Pages = sysconf(_SC_AVPHYS_PAGES);
	const auto PageSize = sysconf(_SC_PAGESIZE);
	return Pages > 0 && PageSize > 0 ? std::uint64_t(Pages) * std::uint64_t(PageSize) : 0;
#endif
}
} // namespace Mod::Platform
