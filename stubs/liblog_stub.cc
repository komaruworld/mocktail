// Redirects Android logging calls to stderr on the host.

#include <atomic>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "mocktail/platform/android_log_observer.h"

// Android log priorities
enum AndroidLogPriority {
  ANDROID_LOG_UNKNOWN = 0,
  ANDROID_LOG_DEFAULT,
  ANDROID_LOG_VERBOSE,
  ANDROID_LOG_DEBUG,
  ANDROID_LOG_INFO,
  ANDROID_LOG_WARN,
  ANDROID_LOG_ERROR,
  ANDROID_LOG_FATAL,
  ANDROID_LOG_SILENT,
};

static const char* PriorityChar(int prio) {
  switch (prio) {
    case ANDROID_LOG_VERBOSE: return "V";
    case ANDROID_LOG_DEBUG:   return "D";
    case ANDROID_LOG_INFO:    return "I";
    case ANDROID_LOG_WARN:    return "W";
    case ANDROID_LOG_ERROR:   return "E";
    case ANDROID_LOG_FATAL:   return "F";
    default:                  return "?";
  }
}

namespace {

std::atomic<MocktailAndroidLogObserver> g_log_observer{nullptr};

void NotifyObserver(int priority, const char* tag, const char* message) {
  MocktailAndroidLogObserver observer =
      g_log_observer.load(std::memory_order_acquire);
  if (observer != nullptr) {
    observer(priority, tag, message);
  }
}

}  // namespace

extern "C" {

void mocktail_android_log_set_observer(MocktailAndroidLogObserver observer) {
  g_log_observer.store(observer, std::memory_order_release);
}

int __android_log_print(int prio, const char* tag, const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  char message[4096];
  message[0] = '\0';
  int ret = 0;
  if (fmt != nullptr) {
    va_list message_args;
    va_copy(message_args, args);
    ret = vsnprintf(message, sizeof(message), fmt, message_args);
    va_end(message_args);
  }
  if (ret >= 0 && static_cast<size_t>(ret) < sizeof(message)) {
    // One write per line. stderr is unbuffered and usually a pipe to the
    // session log, so separate prefix, body and newline writes cost three
    // system calls and three wake-ups of the log process, and let lines from
    // other threads land in between.
    fprintf(stderr, "[%s/%s] %s\n", PriorityChar(prio), tag ? tag : "?",
            message);
  } else {
    // Longer than the buffer (or a formatting error): keep the full text.
    fprintf(stderr, "[%s/%s] ", PriorityChar(prio), tag ? tag : "?");
    ret = fmt != nullptr ? vfprintf(stderr, fmt, args) : 0;
    fprintf(stderr, "\n");
  }
  va_end(args);
  NotifyObserver(prio, tag, message);
  return ret;
}

int __android_log_write(int prio, const char* tag, const char* text) {
  const int result = fprintf(stderr, "[%s/%s] %s\n", PriorityChar(prio),
                             tag ? tag : "?", text ? text : "");
  NotifyObserver(prio, tag, text ? text : "");
  return result;
}

void __android_log_assert(const char* cond, const char* tag,
                           const char* fmt, ...) {
  fprintf(stderr, "[F/%s] Assert failed: %s\n", tag ? tag : "?",
          cond ? cond : "");
  if (fmt) {
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fprintf(stderr, "\n");
  }
  __builtin_trap();
}

int __android_log_buf_write(int, int prio, const char* tag,
                             const char* text) {
  return __android_log_write(prio, tag, text);
}

}  // extern "C"
