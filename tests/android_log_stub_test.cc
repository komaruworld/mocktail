#include <gtest/gtest.h>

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

// Runs `log` with stderr redirected to a pipe and returns every chunk the
// pipe received, one element per read. A pipe keeps write boundaries only
// while the reader keeps up, so each chunk is drained right after `log`.
class CapturedStderr {
 public:
  CapturedStderr() {
    EXPECT_EQ(pipe(pipe_), 0);
    (void)fflush(stderr);
    saved_ = dup(STDERR_FILENO);
    EXPECT_EQ(dup2(pipe_[1], STDERR_FILENO), STDERR_FILENO);
  }
  ~CapturedStderr() {
    (void)dup2(saved_, STDERR_FILENO);
    close(saved_);
    close(pipe_[0]);
    close(pipe_[1]);
  }
  // Reads one chunk: everything written so far, up to the buffer size.
  std::string ReadChunk() {
    std::string chunk(65536, '\0');
    const ssize_t size = read(pipe_[0], chunk.data(), chunk.size());
    chunk.resize(size > 0 ? static_cast<size_t>(size) : 0);
    return chunk;
  }

 private:
  int pipe_[2] = {-1, -1};
  int saved_ = -1;
};

TEST(AndroidLogStubTest, WritesAPrefixedLineAndNotifiesTheObserver) {
  mocktail_android_log_set_observer(Observe);
  g_observed.clear();
  CapturedStderr captured;
  const int result =
      __android_log_print(kAndroidLogInfo, "engine", "%s %d", "frame", 7);
  EXPECT_EQ(captured.ReadChunk(), "[I/engine] frame 7\n");
  EXPECT_EQ(result, 7);
  EXPECT_EQ(g_observed, "frame 7");
  mocktail_android_log_set_observer(nullptr);
}

TEST(AndroidLogStubTest, ToleratesMissingTagAndFormat) {
  CapturedStderr captured;
  EXPECT_EQ(__android_log_print(kAndroidLogInfo, nullptr, nullptr), 0);
  EXPECT_EQ(captured.ReadChunk(), "[I/?] \n");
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
    const std::string chunk = captured.ReadChunk();
    ASSERT_FALSE(chunk.empty());
    output += chunk;
  }
  EXPECT_EQ(output, expected);
}

}  // namespace
