#include <gtest/gtest.h>

#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <string>

#include "mocktail/platform/android_log_observer.h"

extern "C" int __android_log_print(int prio, const char* tag, const char* fmt,
                                   ...);

namespace {

constexpr int kAndroidLogInfo = 4;

std::string g_observed;

void Observe(int, const char*, const char* message) { g_observed = message; }

// Redirects stderr to a packet socket, which keeps write boundaries: each
// read returns exactly what one write sent.
class CapturedStderr {
 public:
  CapturedStderr() {
    EXPECT_EQ(socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sockets_), 0);
    (void)fflush(stderr);
    saved_ = dup(STDERR_FILENO);
    EXPECT_EQ(dup2(sockets_[1], STDERR_FILENO), STDERR_FILENO);
  }
  ~CapturedStderr() {
    (void)dup2(saved_, STDERR_FILENO);
    close(saved_);
    close(sockets_[0]);
    close(sockets_[1]);
  }
  std::string ReadOneWrite() {
    std::string packet(65536, '\0');
    const ssize_t size = read(sockets_[0], packet.data(), packet.size());
    packet.resize(size > 0 ? static_cast<size_t>(size) : 0);
    return packet;
  }

 private:
  int sockets_[2] = {-1, -1};
  int saved_ = -1;
};

TEST(AndroidLogStubTest, SendsALineInOneWriteAndNotifiesTheObserver) {
  mocktail_android_log_set_observer(Observe);
  g_observed.clear();
  CapturedStderr captured;
  const int result =
      __android_log_print(kAndroidLogInfo, "engine", "%s %d", "frame", 7);
  EXPECT_EQ(captured.ReadOneWrite(), "[I/engine] frame 7\n");
  EXPECT_EQ(result, 7);
  EXPECT_EQ(g_observed, "frame 7");
  mocktail_android_log_set_observer(nullptr);
}

TEST(AndroidLogStubTest, ToleratesMissingTagAndFormat) {
  CapturedStderr captured;
  EXPECT_EQ(__android_log_print(kAndroidLogInfo, nullptr, nullptr), 0);
  EXPECT_EQ(captured.ReadOneWrite(), "[I/?] \n");
}

TEST(AndroidLogStubTest, KeepsMessagesLongerThanItsBuffer) {
  const std::string body(6000, 'x');
  CapturedStderr captured;
  const int result =
      __android_log_print(kAndroidLogInfo, "engine", "%s", body.c_str());
  EXPECT_EQ(result, 6000);
  std::string output;
  const std::string expected = "[I/engine] " + body + "\n";
  while (output.size() < expected.size()) {
    const std::string packet = captured.ReadOneWrite();
    ASSERT_FALSE(packet.empty());
    output += packet;
  }
  EXPECT_EQ(output, expected);
}

}  // namespace
