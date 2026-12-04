#include "compat/cpu_topology.h"

#include <gtest/gtest.h>
#include <sched.h>
#include <unistd.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace mocktail::compat {
namespace {

class SyntheticSysfsTree {
 public:
  SyntheticSysfsTree() {
    static std::atomic<unsigned long long> counter{0};
    root_ = std::filesystem::temp_directory_path() /
            ("mocktail_cpu_topology_test_" + std::to_string(getpid()) + "_" +
             std::to_string(counter.fetch_add(1, std::memory_order_relaxed)));
    std::filesystem::create_directories(root_);
  }

  ~SyntheticSysfsTree() {
    std::error_code ec;
    std::filesystem::remove_all(root_, ec);
  }

  std::string path() const { return root_.string(); }

  void AddCpu(int cpu, int package_id, int core_id,
              const std::string& shared_l3_list, bool write_index3 = true) {
    const std::filesystem::path cpu_dir = root_ / ("cpu" + std::to_string(cpu));
    const std::filesystem::path topo_dir = cpu_dir / "topology";
    std::filesystem::create_directories(topo_dir);
    WriteFile(topo_dir / "physical_package_id",
              std::to_string(package_id) + "\n");
    WriteFile(topo_dir / "core_id", std::to_string(core_id) + "\n");
    if (write_index3) {
      const std::filesystem::path index3_dir = cpu_dir / "cache" / "index3";
      std::filesystem::create_directories(index3_dir);
      WriteFile(index3_dir / "shared_cpu_list", shared_l3_list);
    }
  }

 private:
  static void WriteFile(const std::filesystem::path& path,
                        const std::string& content) {
    std::ofstream output(path);
    output << content;
  }

  std::filesystem::path root_;
};

cpu_set_t MakeCpuSet(const std::vector<int>& cpus) {
  cpu_set_t mask;
  CPU_ZERO(&mask);
  for (int cpu : cpus) {
    CPU_SET(cpu, &mask);
  }
  return mask;
}

TEST(CpuTopologyTest, ParsesValidAndRejectsMalformedCpuLists) {
  std::vector<int> cpus;
  EXPECT_TRUE(ParseCpuList("0-2,6-8\n", &cpus));
  EXPECT_EQ(cpus, (std::vector<int>{0, 1, 2, 6, 7, 8}));

  EXPECT_TRUE(ParseCpuList(" 3 ", &cpus));
  EXPECT_EQ(cpus, (std::vector<int>{3}));

  EXPECT_TRUE(ParseCpuList("0, 2-4, 2", &cpus));
  EXPECT_EQ(cpus, (std::vector<int>{0, 2, 3, 4}));

  EXPECT_FALSE(ParseCpuList("", &cpus));
  EXPECT_FALSE(ParseCpuList("   \n", &cpus));
  EXPECT_FALSE(ParseCpuList("0,,1", &cpus));
  EXPECT_FALSE(ParseCpuList(",0", &cpus));
  EXPECT_FALSE(ParseCpuList("0,", &cpus));
  EXPECT_FALSE(ParseCpuList("5-2", &cpus));
  EXPECT_FALSE(ParseCpuList("0-1-2", &cpus));
  EXPECT_FALSE(ParseCpuList("abc", &cpus));
  EXPECT_FALSE(ParseCpuList("-1", &cpus));
  EXPECT_FALSE(ParseCpuList("0", nullptr));
}

TEST(CpuTopologyTest, Fixture1_Zen2Ryzen3600TwoCcxs) {
  SyntheticSysfsTree sysfs;
  // CCX 0: cores 0,1,2 with SMT siblings 6,7,8
  for (int c = 0; c < 3; ++c) {
    sysfs.AddCpu(c, 0, c, "0-2,6-8\n");
    sysfs.AddCpu(c + 6, 0, c, "0-2,6-8\n");
  }
  // CCX 1: cores 3,4,5 with SMT siblings 9,10,11
  for (int c = 3; c < 6; ++c) {
    sysfs.AddCpu(c, 0, c, "3-5,9-11\n");
    sysfs.AddCpu(c + 6, 0, c, "3-5,9-11\n");
  }

  const cpu_set_t allowed = MakeCpuSet({0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11});
  const auto domains = DiscoverL3Domains(sysfs.path(), &allowed);
  ASSERT_EQ(domains.size(), 2U);
  EXPECT_EQ(domains[0].cpus, (std::vector<int>{0, 1, 2, 6, 7, 8}));
  EXPECT_EQ(domains[0].physical_cores, 3);
  EXPECT_EQ(domains[1].cpus, (std::vector<int>{3, 4, 5, 9, 10, 11}));
  EXPECT_EQ(domains[1].physical_cores, 3);

  std::size_t primary = 99;
  std::size_t secondary = 99;
  EXPECT_TRUE(SelectPrimaryAndSecondaryDomains(domains, 9, &primary, &secondary));
  EXPECT_EQ(primary, 1U);
  EXPECT_EQ(secondary, 0U);
}

TEST(CpuTopologyTest, Fixture2_Zen3Zen4MultiCcd) {
  SyntheticSysfsTree sysfs;
  // CCD 0: physical cores 0-7, SMT 16-23
  for (int c = 0; c < 8; ++c) {
    sysfs.AddCpu(c, 0, c, "0-7,16-23\n");
    sysfs.AddCpu(c + 16, 0, c, "0-7,16-23\n");
  }
  // CCD 1: physical cores 8-15, SMT 24-31
  for (int c = 8; c < 16; ++c) {
    sysfs.AddCpu(c, 0, c, "8-15,24-31\n");
    sysfs.AddCpu(c + 16, 0, c, "8-15,24-31\n");
  }

  std::vector<int> all_cpus(32);
  for (int i = 0; i < 32; ++i) all_cpus[static_cast<std::size_t>(i)] = i;
  const cpu_set_t allowed = MakeCpuSet(all_cpus);

  const auto domains = DiscoverL3Domains(sysfs.path(), &allowed);
  ASSERT_EQ(domains.size(), 2U);
  EXPECT_EQ(domains[0].physical_cores, 8);
  EXPECT_EQ(domains[1].physical_cores, 8);
  EXPECT_EQ(domains[0].cpus.size(), 16U);
  EXPECT_EQ(domains[1].cpus.size(), 16U);

  std::size_t primary = 99;
  std::size_t secondary = 99;
  EXPECT_TRUE(SelectPrimaryAndSecondaryDomains(domains, 2, &primary, &secondary));
  EXPECT_EQ(primary, 0U);
  EXPECT_EQ(secondary, 1U);
}

TEST(CpuTopologyTest, Fixture3_IntelSingleL3WithSmt) {
  SyntheticSysfsTree sysfs;
  for (int c = 0; c < 8; ++c) {
    sysfs.AddCpu(c, 0, c, "0-15\n");
    sysfs.AddCpu(c + 8, 0, c, "0-15\n");
  }
  std::vector<int> all_cpus(16);
  for (int i = 0; i < 16; ++i) all_cpus[static_cast<std::size_t>(i)] = i;
  const cpu_set_t allowed = MakeCpuSet(all_cpus);

  const auto domains = DiscoverL3Domains(sysfs.path(), &allowed);
  ASSERT_EQ(domains.size(), 1U);
  EXPECT_EQ(domains[0].physical_cores, 8);
  EXPECT_EQ(domains[0].cpus.size(), 16U);

  std::size_t primary = 0;
  std::size_t secondary = 0;
  EXPECT_FALSE(SelectPrimaryAndSecondaryDomains(domains, 0, &primary, &secondary));
}

TEST(CpuTopologyTest, Fixture4_IntelHybridPEOneL3) {
  SyntheticSysfsTree sysfs;
  // 4 P-cores with SMT (CPUs 0-7) + 8 E-cores without SMT (CPUs 8-15).
  for (int p = 0; p < 4; ++p) {
    sysfs.AddCpu(p * 2, 0, p, "0-15\n");
    sysfs.AddCpu(p * 2 + 1, 0, p, "0-15\n");
  }
  for (int e = 0; e < 8; ++e) {
    sysfs.AddCpu(8 + e, 0, 4 + e, "0-15\n");
  }
  std::vector<int> all_cpus(16);
  for (int i = 0; i < 16; ++i) all_cpus[static_cast<std::size_t>(i)] = i;
  const cpu_set_t allowed = MakeCpuSet(all_cpus);

  const auto domains = DiscoverL3Domains(sysfs.path(), &allowed);
  ASSERT_EQ(domains.size(), 1U);
  EXPECT_EQ(domains[0].physical_cores, 12);
  EXPECT_EQ(domains[0].cpus.size(), 16U);

  std::size_t primary = 0;
  std::size_t secondary = 0;
  EXPECT_FALSE(SelectPrimaryAndSecondaryDomains(domains, 0, &primary, &secondary));
}

TEST(CpuTopologyTest, Fixture5_Aarch64BigLittleWithoutIndex3) {
  SyntheticSysfsTree sysfs;
  for (int c = 0; c < 8; ++c) {
    sysfs.AddCpu(c, 0, c, "", /*write_index3=*/false);
  }
  const cpu_set_t allowed = MakeCpuSet({0, 1, 2, 3, 4, 5, 6, 7});
  const auto domains = DiscoverL3Domains(sysfs.path(), &allowed);
  ASSERT_EQ(domains.size(), 1U);
  EXPECT_EQ(domains[0].cpus, (std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7}));
  EXPECT_EQ(domains[0].physical_cores, 8);

  std::size_t primary = 0;
  std::size_t secondary = 0;
  EXPECT_FALSE(SelectPrimaryAndSecondaryDomains(domains, 4, &primary, &secondary));
}

TEST(CpuTopologyTest, Fixture6_DualSocketTwoPackages) {
  SyntheticSysfsTree sysfs;
  // Package 0: CPUs 0-3 (core_id 0-3)
  for (int c = 0; c < 4; ++c) {
    sysfs.AddCpu(c, 0, c, "0-3\n");
  }
  // Package 1: CPUs 4-7 (same core_ids 0-3 on a different physical_package_id)
  for (int c = 0; c < 4; ++c) {
    sysfs.AddCpu(c + 4, 1, c, "4-7\n");
  }
  const cpu_set_t allowed = MakeCpuSet({0, 1, 2, 3, 4, 5, 6, 7});
  const auto domains = DiscoverL3Domains(sysfs.path(), &allowed);
  ASSERT_EQ(domains.size(), 2U);
  EXPECT_EQ(domains[0].cpus, (std::vector<int>{0, 1, 2, 3}));
  EXPECT_EQ(domains[0].physical_cores, 4);
  EXPECT_EQ(domains[1].cpus, (std::vector<int>{4, 5, 6, 7}));
  EXPECT_EQ(domains[1].physical_cores, 4);
}

TEST(CpuTopologyTest, Fixture7_AllowedMaskExcludesEntireDomain) {
  SyntheticSysfsTree sysfs;
  for (int c = 0; c < 3; ++c) {
    sysfs.AddCpu(c, 0, c, "0-2,6-8\n");
    sysfs.AddCpu(c + 6, 0, c, "0-2,6-8\n");
  }
  for (int c = 3; c < 6; ++c) {
    sysfs.AddCpu(c, 0, c, "3-5,9-11\n");
    sysfs.AddCpu(c + 6, 0, c, "3-5,9-11\n");
  }
  // Cgroup / taskset confines process to CCX 0 only.
  const cpu_set_t allowed = MakeCpuSet({0, 1, 2, 6, 7, 8});
  const auto domains = DiscoverL3Domains(sysfs.path(), &allowed);
  ASSERT_EQ(domains.size(), 1U);
  EXPECT_EQ(domains[0].cpus, (std::vector<int>{0, 1, 2, 6, 7, 8}));
  EXPECT_EQ(domains[0].physical_cores, 3);

  std::size_t primary = 0;
  std::size_t secondary = 0;
  EXPECT_FALSE(SelectPrimaryAndSecondaryDomains(domains, 1, &primary, &secondary));
}

TEST(CpuTopologyTest, Fixture8_MalformedOrEmptySharedCpuListFallsBack) {
  SyntheticSysfsTree sysfs;
  sysfs.AddCpu(0, 0, 0, "garbage\n");
  sysfs.AddCpu(1, 0, 1, "\n");
  const cpu_set_t allowed = MakeCpuSet({0, 1});
  const auto domains = DiscoverL3Domains(sysfs.path(), &allowed);
  ASSERT_EQ(domains.size(), 1U);
  EXPECT_EQ(domains[0].cpus, (std::vector<int>{0, 1}));
  EXPECT_EQ(domains[0].physical_cores, 2);
}

TEST(CpuTopologyTest, Fixture9_NonexistentSysfsRootFallsBack) {
  const cpu_set_t allowed = MakeCpuSet({0, 1, 2, 3});
  const auto domains =
      DiscoverL3Domains("/nonexistent/mocktail_sysfs_root", &allowed);
  ASSERT_EQ(domains.size(), 1U);
  EXPECT_EQ(domains[0].cpus, (std::vector<int>{0, 1, 2, 3}));
  EXPECT_EQ(domains[0].physical_cores, 4);
}

TEST(CpuTopologyTest, Fixture10_SingleCpuSystem) {
  SyntheticSysfsTree sysfs;
  sysfs.AddCpu(0, 0, 0, "0\n");
  const cpu_set_t allowed = MakeCpuSet({0});
  const auto domains = DiscoverL3Domains(sysfs.path(), &allowed);
  ASSERT_EQ(domains.size(), 1U);
  EXPECT_EQ(domains[0].cpus, (std::vector<int>{0}));
  EXPECT_EQ(domains[0].physical_cores, 1);

  std::size_t primary = 0;
  std::size_t secondary = 0;
  EXPECT_FALSE(SelectPrimaryAndSecondaryDomains(domains, 0, &primary, &secondary));
}

}  // namespace
}  // namespace mocktail::compat
