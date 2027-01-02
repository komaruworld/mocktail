#include "compat/cpu_topology.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <utility>

namespace mocktail::compat {
namespace {

std::string_view TrimAsciiWhitespace(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t' ||
                           text.front() == '\n' || text.front() == '\r')) {
    text.remove_prefix(1);
  }
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t' ||
                           text.back() == '\n' || text.back() == '\r')) {
    text.remove_suffix(1);
  }
  return text;
}

bool ParseNonNegativeCpu(std::string_view token, int* cpu) {
  token = TrimAsciiWhitespace(token);
  if (token.empty()) {
    return false;
  }
  for (char ch : token) {
    if (ch < '0' || ch > '9') {
      return false;
    }
  }
  int value = -1;
  const char* begin = token.data();
  const char* end = begin + token.size();
  const std::from_chars_result parsed = std::from_chars(begin, end, value);
  if (parsed.ec != std::errc() || parsed.ptr != end || value < 0 ||
      value >= CPU_SETSIZE) {
    return false;
  }
  *cpu = value;
  return true;
}

bool ReadFileToString(const std::string& path, std::string* contents) {
  std::ifstream input(path);
  if (!input.is_open()) {
    return false;
  }
  std::string buffer((std::istreambuf_iterator<char>(input)),
                     std::istreambuf_iterator<char>());
  if (input.bad()) {
    return false;
  }
  *contents = std::move(buffer);
  return true;
}

bool ReadTopologyInt(const std::string& sysfs_cpu_root, int cpu,
                     std::string_view field, int* value) {
  const std::string path = sysfs_cpu_root + "/cpu" + std::to_string(cpu) +
                           "/topology/" + std::string(field);
  std::string content;
  if (!ReadFileToString(path, &content)) {
    return false;
  }
  const std::string_view trimmed = TrimAsciiWhitespace(content);
  if (trimmed.empty()) {
    return false;
  }
  const char* begin = trimmed.data();
  const char* end = begin + trimmed.size();
  const std::from_chars_result parsed = std::from_chars(begin, end, *value);
  return parsed.ec == std::errc() && parsed.ptr == end;
}

std::vector<int> CollectAllowedCpus(const cpu_set_t* allowed) {
  cpu_set_t mask;
  CPU_ZERO(&mask);
  if (allowed != nullptr) {
    mask = *allowed;
  } else if (sched_getaffinity(0, sizeof(mask), &mask) != 0) {
    const unsigned count = std::max(1U, std::thread::hardware_concurrency());
    std::vector<int> fallback;
    const int limit = std::min<int>(static_cast<int>(count), CPU_SETSIZE);
    fallback.reserve(static_cast<std::size_t>(limit));
    for (int cpu = 0; cpu < limit; ++cpu) {
      fallback.push_back(cpu);
    }
    return fallback;
  }

  std::vector<int> cpus;
  for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
    if (CPU_ISSET(cpu, &mask)) {
      cpus.push_back(cpu);
    }
  }
  return cpus;
}

std::vector<L3Domain> SingleFallbackDomain(const std::vector<int>& allowed_cpus,
                                           const std::string& sysfs_cpu_root) {
  if (allowed_cpus.empty()) {
    return {};
  }
  L3Domain domain;
  domain.cpus = allowed_cpus;
  domain.physical_cores =
      CountPhysicalCoresInCpus(domain.cpus, sysfs_cpu_root);
  return {std::move(domain)};
}

}  // namespace

bool ParseCpuList(std::string_view text, std::vector<int>* cpus) {
  if (cpus == nullptr) {
    return false;
  }
  cpus->clear();

  const std::string_view trimmed = TrimAsciiWhitespace(text);
  if (trimmed.empty()) {
    return false;
  }

  std::vector<int> parsed;
  std::size_t pos = 0;
  while (pos <= trimmed.size()) {
    const std::size_t comma = trimmed.find(',', pos);
    const std::string_view item =
        comma == std::string_view::npos
            ? trimmed.substr(pos)
            : trimmed.substr(pos, comma - pos);
    const std::string_view clean_item = TrimAsciiWhitespace(item);
    if (clean_item.empty()) {
      return false;
    }

    const std::size_t dash = clean_item.find('-');
    if (dash == std::string_view::npos) {
      int cpu = -1;
      if (!ParseNonNegativeCpu(clean_item, &cpu)) {
        return false;
      }
      parsed.push_back(cpu);
    } else {
      if (clean_item.find('-', dash + 1) != std::string_view::npos) {
        return false;
      }
      int start = -1;
      int end = -1;
      if (!ParseNonNegativeCpu(clean_item.substr(0, dash), &start) ||
          !ParseNonNegativeCpu(clean_item.substr(dash + 1), &end) ||
          start > end) {
        return false;
      }
      for (int cpu = start; cpu <= end; ++cpu) {
        parsed.push_back(cpu);
      }
    }

    if (comma == std::string_view::npos) {
      break;
    }
    pos = comma + 1;
    if (pos == trimmed.size()) {
      return false;
    }
  }

  std::sort(parsed.begin(), parsed.end());
  parsed.erase(std::unique(parsed.begin(), parsed.end()), parsed.end());
  *cpus = std::move(parsed);
  return !cpus->empty();
}

int CountPhysicalCoresInCpus(const std::vector<int>& cpus,
                             const std::string& sysfs_cpu_root) {
  if (cpus.empty()) {
    return 0;
  }
  std::set<std::pair<int, int>> physical_cores;
  for (int cpu : cpus) {
    int package_id = 0;
    int core_id = 0;
    if (!ReadTopologyInt(sysfs_cpu_root, cpu, "physical_package_id",
                         &package_id) ||
        !ReadTopologyInt(sysfs_cpu_root, cpu, "core_id", &core_id)) {
      return static_cast<int>(cpus.size());
    }
    physical_cores.emplace(package_id, core_id);
  }
  return physical_cores.empty() ? static_cast<int>(cpus.size())
                                : static_cast<int>(physical_cores.size());
}

std::vector<L3Domain> DiscoverL3Domains(const std::string& sysfs_cpu_root,
                                        const cpu_set_t* allowed) {
  const std::vector<int> allowed_cpus = CollectAllowedCpus(allowed);
  if (allowed_cpus.empty()) {
    return {};
  }

  std::set<int> allowed_set(allowed_cpus.begin(), allowed_cpus.end());
  std::map<std::vector<int>, L3Domain> domain_map;
  std::set<int> covered_cpus;

  for (int cpu : allowed_cpus) {
    const std::string shared_path = sysfs_cpu_root + "/cpu" +
                                    std::to_string(cpu) +
                                    "/cache/index3/shared_cpu_list";
    std::string shared_text;
    std::vector<int> shared_cpus;
    if (!ReadFileToString(shared_path, &shared_text) ||
        !ParseCpuList(shared_text, &shared_cpus)) {
      return SingleFallbackDomain(allowed_cpus, sysfs_cpu_root);
    }

    std::vector<int> filtered;
    filtered.reserve(shared_cpus.size());
    bool contains_self = false;
    for (int member : shared_cpus) {
      if (member == cpu) {
        contains_self = true;
      }
      if (allowed_set.count(member) != 0) {
        filtered.push_back(member);
      }
    }
    if (!contains_self || filtered.empty()) {
      return SingleFallbackDomain(allowed_cpus, sysfs_cpu_root);
    }

    if (domain_map.find(filtered) == domain_map.end()) {
      L3Domain domain;
      domain.physical_cores =
          CountPhysicalCoresInCpus(filtered, sysfs_cpu_root);
      domain.cpus = filtered;
      domain_map.emplace(filtered, std::move(domain));
    }
    covered_cpus.insert(cpu);
  }

  if (covered_cpus.size() != allowed_set.size() || domain_map.empty()) {
    return SingleFallbackDomain(allowed_cpus, sysfs_cpu_root);
  }

  std::vector<L3Domain> domains;
  domains.reserve(domain_map.size());
  for (auto& [key, domain] : domain_map) {
    (void)key;
    domains.push_back(std::move(domain));
  }
  std::sort(domains.begin(), domains.end(),
            [](const L3Domain& a, const L3Domain& b) {
              return a.cpus.front() < b.cpus.front();
            });
  return domains;
}

bool SelectPrimaryAndSecondaryDomains(const std::vector<L3Domain>& domains,
                                      int initial_cpu,
                                      std::size_t* primary_index,
                                      std::size_t* secondary_index) {
  if (domains.size() < 2 || primary_index == nullptr ||
      secondary_index == nullptr) {
    return false;
  }
  std::size_t primary = 0;
  if (initial_cpu >= 0) {
    for (std::size_t idx = 0; idx < domains.size(); ++idx) {
      const auto& cpus = domains[idx].cpus;
      if (std::find(cpus.begin(), cpus.end(), initial_cpu) != cpus.end()) {
        primary = idx;
        break;
      }
    }
  }
  const std::size_t secondary = (primary + 1) % domains.size();
  *primary_index = primary;
  *secondary_index = secondary;
  return true;
}

}  // namespace mocktail::compat
