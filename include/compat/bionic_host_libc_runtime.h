#ifndef MOCKTAIL_COMPAT_BIONIC_HOST_LIBC_RUNTIME_H_
#define MOCKTAIL_COMPAT_BIONIC_HOST_LIBC_RUNTIME_H_

#include <sys/sysinfo.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <sys/utsname.h>

#include <cstddef>
#include <cstdint>
#include <mutex>

namespace mocktail::compat {

// Android uses size_t fields here; glibc uses int and musl has no equivalent.
// An all-zero fallback means unknown, not zero usage.
struct BionicMallinfoSnapshot {
  size_t arena;
  size_t ordblks;
  size_t smblks;
  size_t hblks;
  size_t hblkhd;
  size_t usmblks;
  size_t fsmblks;
  size_t uordblks;
  size_t fordblks;
  size_t keepcost;
};

struct BionicLocaleState;
using BionicLocale = BionicLocaleState*;
using BionicThreadDestructor = void (*)(void*);

// Bionic uses size_t where musl uses 32-bit socklen_t.
struct BionicMessageHeader {
  void* msg_name = nullptr;
  uint32_t msg_namelen = 0;
  iovec* msg_iov = nullptr;
  size_t msg_iovlen = 0;
  void* msg_control = nullptr;
  size_t msg_controllen = 0;
  int msg_flags = 0;
};

struct BionicControlMessageHeader {
  size_t cmsg_len = 0;
  int cmsg_level = 0;
  int cmsg_type = 0;
};

// Malformed or truncated control buffers return nullptr.
BionicControlMessageHeader* BionicCmsgNextHeader(
    BionicMessageHeader* message, BionicControlMessageHeader* current) noexcept;

// Uses libstdc++'s Itanium ABI on both supported libc implementations.
int BionicCxaThreadAtExit(BionicThreadDestructor destructor, void* argument,
                          void* dso_handle) noexcept;

// Falls back to /dev/urandom; never returns partial or predictable bytes.
void BionicArc4RandomBuffer(void* buffer, size_t size) noexcept;

BionicMallinfoSnapshot BionicMallinfo() noexcept;
bool BionicMallinfoHasHostTelemetry() noexcept;

// glibc answers mallinfo by walking every free chunk of every arena with the
// arena locked: milliseconds on a fragmented heap, where Android's allocator
// reads counters. Roblox asks for one field per call, three calls in a row, so
// one walk serves every call made within the interval.
class BionicMallinfoCache {
 public:
  using Sampler = BionicMallinfoSnapshot (*)() noexcept;
  static constexpr std::uint64_t kDefaultIntervalNs = 1000000000ULL;

  explicit BionicMallinfoCache(Sampler sampler,
                               std::uint64_t interval_ns = kDefaultIntervalNs)
      : sampler_(sampler), interval_ns_(interval_ns) {}

  BionicMallinfoSnapshot Get(std::uint64_t now_ns) noexcept;

 private:
  Sampler sampler_;
  std::uint64_t interval_ns_;
  std::mutex mutex_;
  bool sampled_ = false;
  std::uint64_t sampled_at_ns_ = 0;
  BionicMallinfoSnapshot snapshot_{};
};

void NormalizeBionicSysInfo(struct sysinfo* info) noexcept;
int BionicSysInfo(struct sysinfo* info) noexcept;
bool NormalizeLinuxulatorUnameVersion(struct utsname* name,
                                      const char* linux_version) noexcept;
int BionicUname(struct utsname* name) noexcept;
uid_t NormalizeBionicApplicationUid(uid_t host_uid) noexcept;
uid_t BionicGetUid() noexcept;
uid_t BionicGetEffectiveUid() noexcept;

// POSIX strerror_r contract: zero on success, -1/ERANGE on truncation.
int BionicStrError(int error_number, char* buffer, size_t buffer_size) noexcept;

// Parses under host C locale without passing an incompatible Bionic locale_t.
long long BionicStrToLongLongLocale(const char* text, char** end, int base,
                                    BionicLocale locale) noexcept;
unsigned long long BionicStrToUnsignedLongLongLocale(
    const char* text, char** end, int base, BionicLocale locale) noexcept;

}  // namespace mocktail::compat

extern "C" {

mocktail::compat::BionicControlMessageHeader* mocktail_bionic_cmsg_nxthdr(
    mocktail::compat::BionicMessageHeader* message,
    mocktail::compat::BionicControlMessageHeader* current);
int mocktail_bionic_cxa_thread_atexit_impl(
    mocktail::compat::BionicThreadDestructor destructor, void* argument,
    void* dso_handle);
void mocktail_bionic_arc4random_buf(void* buffer, size_t size);
int mocktail_bionic_atoi(const char* text);
mocktail::compat::BionicMallinfoSnapshot mocktail_bionic_mallinfo();
int mocktail_bionic_sysinfo(struct sysinfo* info);
int mocktail_bionic_uname(struct utsname* name);
uid_t mocktail_bionic_getuid();
uid_t mocktail_bionic_geteuid();
int mocktail_bionic_strerror_r(int error_number, char* buffer,
                               size_t buffer_size);
long long mocktail_bionic_strtoll_l(const char* text, char** end, int base,
                                    mocktail::compat::BionicLocale locale);
unsigned long long mocktail_bionic_strtoull_l(
    const char* text, char** end, int base,
    mocktail::compat::BionicLocale locale);

}  // extern "C"

#endif  // MOCKTAIL_COMPAT_BIONIC_HOST_LIBC_RUNTIME_H_
