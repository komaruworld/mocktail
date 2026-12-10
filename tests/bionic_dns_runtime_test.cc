#include "compat/bionic_dns_runtime.h"

#include <gtest/gtest.h>
#include <netdb.h>
#include <sys/socket.h>

namespace mocktail {
namespace compat {
namespace {

TEST(BionicDnsRuntimeTest, BlocksOnlyCrashUploadInfrastructure) {
  EXPECT_TRUE(IsBlockedCrashReportUploadHost("upload.crashes.rbxinfra.com"));
  EXPECT_TRUE(IsBlockedCrashReportUploadHost("UPLOAD.CRASHES.RBXINFRA.COM."));
  EXPECT_TRUE(IsBlockedCrashReportUploadHost("uploads.backtrace.rbx.com"));
  EXPECT_TRUE(IsBlockedCrashReportUploadHost("tenant.sp.backtrace.io"));
  EXPECT_TRUE(IsBlockedCrashReportUploadHost("backtrace.io"));

  EXPECT_FALSE(IsBlockedCrashReportUploadHost("auth.roblox.com"));
  EXPECT_FALSE(IsBlockedCrashReportUploadHost("assetdelivery.roblox.com"));
  EXPECT_FALSE(IsBlockedCrashReportUploadHost("apis.roblox.com"));
  EXPECT_FALSE(IsBlockedCrashReportUploadHost("notcrashes.rbxinfra.com"));
  EXPECT_FALSE(IsBlockedCrashReportUploadHost(
      "upload.crashes.rbxinfra.com.example.org"));
}

TEST(BionicDnsRuntimeTest, RejectsCrashHostBeforeAddressResolution) {
  BionicAddressInfo* result =
      reinterpret_cast<BionicAddressInfo*>(uintptr_t{1});

  EXPECT_EQ(BionicGetAddressInfo("upload.crashes.rbxinfra.com", "443", nullptr,
                                 &result),
            kBionicAddressInfoNameNotFound);
  EXPECT_EQ(result, nullptr);

  h_errno = 0;
  EXPECT_EQ(BionicGetHostByName("uploads.backtrace.rbx.com"), nullptr);
  EXPECT_EQ(h_errno, HOST_NOT_FOUND);
}

TEST(BionicDnsRuntimeTest, PreservesOrdinaryLocalDnsAndBionicLayout) {
  BionicAddressInfo hints;
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  BionicAddressInfo* result = nullptr;

  ASSERT_EQ(BionicGetAddressInfo("localhost", "80", &hints, &result), 0);
  ASSERT_NE(result, nullptr);
  EXPECT_NE(result->ai_addr, nullptr);
  EXPECT_GT(result->ai_addrlen, 0U);
  EXPECT_EQ(result->ai_socktype, SOCK_STREAM);
  BionicFreeAddressInfo(result);

  EXPECT_NE(BionicGetHostByName("localhost"), nullptr);
}

TEST(BionicDnsRuntimeTest, TranslatesBionicAddressInfoFlags) {
  int host = -1;
  ASSERT_TRUE(HostAddressInfoFlags(0, &host));
  EXPECT_EQ(host, 0);
  // Bionic AI_ADDRCONFIG shares its bit with glibc AI_NUMERICSERV.
  ASSERT_TRUE(HostAddressInfoFlags(kBionicAiAddrConfig, &host));
  EXPECT_EQ(host, AI_ADDRCONFIG);
  ASSERT_TRUE(HostAddressInfoFlags(kBionicAiNumericServ, &host));
  EXPECT_EQ(host, AI_NUMERICSERV);
  ASSERT_TRUE(HostAddressInfoFlags(kBionicAiPassive | kBionicAiAddrConfig,
                                   &host));
  EXPECT_EQ(host, AI_PASSIVE | AI_ADDRCONFIG);
  ASSERT_TRUE(HostAddressInfoFlags(
      kBionicAiCanonName | kBionicAiNumericHost, &host));
  EXPECT_EQ(host, AI_CANONNAME | AI_NUMERICHOST);

  EXPECT_EQ(BionicAddressInfoFlags(AI_PASSIVE | AI_ADDRCONFIG),
            kBionicAiPassive | kBionicAiAddrConfig);
  EXPECT_EQ(BionicAddressInfoFlags(AI_NUMERICSERV), kBionicAiNumericServ);
}

TEST(BionicDnsRuntimeTest, RejectsFlagsOutsideBionicMaskLikeAndroid) {
  // Bionic AI_ALL, AI_V4MAPPED_CFG and AI_V4MAPPED fail its AI_MASK check.
  for (const int flag : {0x100, 0x200, 0x800}) {
    EXPECT_FALSE(HostAddressInfoFlags(flag, nullptr)) << flag;
    BionicAddressInfo hints;
    hints.ai_flags = flag;
    BionicAddressInfo* result = nullptr;
    EXPECT_EQ(BionicGetAddressInfo("localhost", "80", &hints, &result),
              kBionicAddressInfoBadFlags)
        << flag;
    EXPECT_EQ(result, nullptr);
  }
}

TEST(BionicDnsRuntimeTest, HonorsBionicNumericServiceFlag) {
  BionicAddressInfo hints;
  hints.ai_flags = kBionicAiNumericServ;
  hints.ai_socktype = SOCK_STREAM;
  BionicAddressInfo* result = nullptr;
  // Passed through untranslated, this bit was glibc AI_V4MAPPED and a
  // service name was looked up anyway.
  EXPECT_NE(BionicGetAddressInfo("localhost", "http", &hints, &result), 0);
  EXPECT_EQ(result, nullptr);

  ASSERT_EQ(BionicGetAddressInfo("localhost", "80", &hints, &result), 0);
  ASSERT_NE(result, nullptr);
  EXPECT_EQ(result->ai_flags & ~kBionicAiNumericServ, 0);
  BionicFreeAddressInfo(result);
}

TEST(BionicDnsRuntimeTest, RejectsMissingResultStorage) {
  EXPECT_NE(BionicGetAddressInfo("localhost", "80", nullptr, nullptr), 0);
  BionicFreeAddressInfo(nullptr);
}

}  // namespace
}  // namespace compat
}  // namespace mocktail
