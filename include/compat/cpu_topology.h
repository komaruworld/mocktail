#ifndef MOCKTAIL_COMPAT_CPU_TOPOLOGY_H_
#define MOCKTAIL_COMPAT_CPU_TOPOLOGY_H_

#include <sched.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace mocktail::compat {

// Represents one shared L3 cache domain (or a single fallback domain when L3
// topology is unavailable).
struct L3Domain {
  std::vector<int> cpus;
  int physical_cores = 0;
};

// Parses a Linux cpulist string (e.g. "0-2,6-8\n") into sorted unique CPU
// indices in [0, CPU_SETSIZE). Rejects empty or malformed input.
bool ParseCpuList(std::string_view text, std::vector<int>* cpus);

// Counts distinct (physical_package_id, core_id) pairs among `cpus` using
// Linux sysfs topology files, falling back to `cpus.size()` when unavailable.
int CountPhysicalCoresInCpus(
    const std::vector<int>& cpus,
    const std::string& sysfs_cpu_root = "/sys/devices/system/cpu");

// Discovers shared L3 cache domains intersected with `allowed` (or the current
// process affinity mask when `allowed` is null). Falls back to a single domain
// covering all allowed CPUs if L3 topology sysfs is missing or malformed.
std::vector<L3Domain> DiscoverL3Domains(
    const std::string& sysfs_cpu_root = "/sys/devices/system/cpu",
    const cpu_set_t* allowed = nullptr);

// Chooses primary (latency) and secondary (background) domain indices when at
// least two domains exist. Returns false if fewer than two domains are active.
bool SelectPrimaryAndSecondaryDomains(const std::vector<L3Domain>& domains,
                                      int initial_cpu,
                                      std::size_t* primary_index,
                                      std::size_t* secondary_index);

}  // namespace mocktail::compat

#endif  // MOCKTAIL_COMPAT_CPU_TOPOLOGY_H_
