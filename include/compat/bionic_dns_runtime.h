#ifndef MOCKTAIL_COMPAT_BIONIC_DNS_RUNTIME_H_
#define MOCKTAIL_COMPAT_BIONIC_DNS_RUNTIME_H_

#include <netdb.h>
#include <sys/socket.h>

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace mocktail {
namespace compat {

// Android x86-64 orders ai_canonname before ai_addr, unlike glibc. Keep the
// guest layout explicit so DNS results never cross the ABI boundary as a host
// addrinfo.
struct BionicAddressInfo {
  int ai_flags = 0;
  int ai_family = 0;
  int ai_socktype = 0;
  int ai_protocol = 0;
  socklen_t ai_addrlen = 0;
  char* ai_canonname = nullptr;
  sockaddr* ai_addr = nullptr;
  BionicAddressInfo* ai_next = nullptr;
};

constexpr int kBionicAddressInfoBadFlags = 3;
constexpr int kBionicAddressInfoNameNotFound = 8;

// Bionic numbers getaddrinfo flags like NetBSD, and glibc gives some of those
// bits other meanings: Bionic AI_ADDRCONFIG (0x400) is glibc AI_NUMERICSERV
// and Bionic AI_NUMERICSERV (0x8) is glibc AI_V4MAPPED.
constexpr int kBionicAiPassive = 0x1;
constexpr int kBionicAiCanonName = 0x2;
constexpr int kBionicAiNumericHost = 0x4;
constexpr int kBionicAiNumericServ = 0x8;
constexpr int kBionicAiAddrConfig = 0x400;

// False for a flag Bionic rejects with EAI_BADFLAGS (anything outside its
// AI_MASK), so the guest sees the same error it would on Android.
bool HostAddressInfoFlags(int bionic_flags, int* host_flags) noexcept;
int BionicAddressInfoFlags(int host_flags) noexcept;

// getnameinfo flags differ the same way: Bionic NI_NUMERICHOST (0x2) is glibc
// NI_NUMERICSERV, so an untranslated numeric conversion turns into a blocking
// reverse DNS query (and NI_NUMERICHOST | NI_NUMERICSERV into NI_NAMEREQD).
constexpr int kBionicNiNoFqdn = 0x1;
constexpr int kBionicNiNumericHost = 0x2;
constexpr int kBionicNiNameReqd = 0x4;
constexpr int kBionicNiNumericServ = 0x8;
constexpr int kBionicNiDgram = 0x10;
constexpr int kBionicNiWithScopeId = 0x20;

// Bionic ignores flags it does not know, and always appends the IPv6 scope
// like glibc does, so NI_WITHSCOPEID and unknown bits translate to nothing.
int HostNameInfoFlags(int bionic_flags) noexcept;

// Matches only upload infrastructure embedded in the supported Roblox
// payloads (plus Backtrace's public service suffix). Ordinary Roblox API,
// asset, auth, and game-session hosts are outside this policy.
bool IsBlockedCrashReportUploadHost(std::string_view host) noexcept;

int BionicGetAddressInfo(const char* node, const char* service,
                         const BionicAddressInfo* hints,
                         BionicAddressInfo** result) noexcept;
void BionicFreeAddressInfo(BionicAddressInfo* info) noexcept;
hostent* BionicGetHostByName(const char* name) noexcept;
int BionicGetNameInfo(const sockaddr* address, socklen_t address_length,
                      char* host, size_t host_length, char* service,
                      size_t service_length, int flags) noexcept;

}  // namespace compat
}  // namespace mocktail

extern "C" {

int mocktail_bionic_getaddrinfo(
    const char* node, const char* service,
    const mocktail::compat::BionicAddressInfo* hints,
    mocktail::compat::BionicAddressInfo** result);
void mocktail_bionic_freeaddrinfo(mocktail::compat::BionicAddressInfo* info);
hostent* mocktail_bionic_gethostbyname(const char* name);
int mocktail_bionic_getnameinfo(const sockaddr* address,
                                socklen_t address_length, char* host,
                                size_t host_length, char* service,
                                size_t service_length, int flags);

}  // extern "C"

#endif  // MOCKTAIL_COMPAT_BIONIC_DNS_RUNTIME_H_
