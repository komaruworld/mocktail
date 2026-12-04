#include "compat/bionic_rwlock_runtime.h"

#include <gtest/gtest.h>

#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

namespace {

TEST(BionicRwlockRuntimeTest, SerializesGuestReadersAndWriter) {
  pthread_rwlock_t guest_storage{};
  ASSERT_EQ(mocktail_bionic_pthread_rwlock_init(&guest_storage, nullptr), 0);
  ASSERT_EQ(mocktail_bionic_pthread_rwlock_rdlock(&guest_storage), 0);

  std::atomic<bool> writer_entered{false};
  std::thread writer([&] {
    EXPECT_EQ(mocktail_bionic_pthread_rwlock_wrlock(&guest_storage), 0);
    writer_entered.store(true, std::memory_order_release);
    EXPECT_EQ(mocktail_bionic_pthread_rwlock_unlock(&guest_storage), 0);
  });

  EXPECT_FALSE(writer_entered.load(std::memory_order_acquire));
  EXPECT_EQ(mocktail_bionic_pthread_rwlock_unlock(&guest_storage), 0);
  writer.join();
  EXPECT_TRUE(writer_entered.load(std::memory_order_acquire));
  EXPECT_EQ(mocktail_bionic_pthread_rwlock_destroy(&guest_storage), 0);
}

TEST(BionicRwlockRuntimeTest, UnlockWakesRawGuestFutexWait) {
  pthread_rwlock_t guest_storage{};
  ASSERT_EQ(mocktail_bionic_pthread_rwlock_init(&guest_storage, nullptr), 0);
  ASSERT_EQ(mocktail_bionic_pthread_rwlock_rdlock(&guest_storage), 0);

  auto* state = reinterpret_cast<int*>(&guest_storage);
  std::atomic<bool> waiting{false};
  std::atomic<int> wait_result{EINVAL};
  std::thread waiter([&] {
    int old_state = __atomic_load_n(state, __ATOMIC_RELAXED);
    const int pending = old_state | (1 << 1);  // kRwlockPendingWritersFlag
    ASSERT_TRUE(__atomic_compare_exchange_n(state, &old_state, pending, false,
                                            __ATOMIC_RELAXED,
                                            __ATOMIC_RELAXED));
    waiting.store(true, std::memory_order_release);
    wait_result.store(
        static_cast<int>(::syscall(SYS_futex, state, FUTEX_WAIT_PRIVATE,
                                   pending, nullptr, nullptr, 0)),
        std::memory_order_release);
  });
  while (!waiting.load(std::memory_order_acquire)) {
    std::this_thread::yield();
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  EXPECT_EQ(mocktail_bionic_pthread_rwlock_unlock(&guest_storage), 0);
  waiter.join();
  EXPECT_EQ(0, wait_result.load(std::memory_order_acquire));
  EXPECT_EQ(0, __atomic_load_n(state, __ATOMIC_RELAXED));
  EXPECT_EQ(mocktail_bionic_pthread_rwlock_destroy(&guest_storage), 0);
}

TEST(BionicRwlockRuntimeTest, UncontendedUnlockClearsAndLeavesNoPendingBits) {
  pthread_rwlock_t guest_storage{};
  ASSERT_EQ(mocktail_bionic_pthread_rwlock_init(&guest_storage, nullptr), 0);
  auto* state = reinterpret_cast<int*>(&guest_storage);

  ASSERT_EQ(mocktail_bionic_pthread_rwlock_rdlock(&guest_storage), 0);
  EXPECT_EQ(mocktail_bionic_pthread_rwlock_unlock(&guest_storage), 0);
  EXPECT_EQ(0, __atomic_load_n(state, __ATOMIC_RELAXED));

  ASSERT_EQ(mocktail_bionic_pthread_rwlock_wrlock(&guest_storage), 0);
  EXPECT_EQ(mocktail_bionic_pthread_rwlock_unlock(&guest_storage), 0);
  EXPECT_EQ(0, __atomic_load_n(state, __ATOMIC_RELAXED));

  // Verify pending bits set during contention are cleared on writer unlock too.
  ASSERT_EQ(mocktail_bionic_pthread_rwlock_wrlock(&guest_storage), 0);
  std::atomic<bool> reader_waiting{false};
  std::thread reader([&] {
    reader_waiting.store(true, std::memory_order_release);
    EXPECT_EQ(mocktail_bionic_pthread_rwlock_rdlock(&guest_storage), 0);
    EXPECT_EQ(mocktail_bionic_pthread_rwlock_unlock(&guest_storage), 0);
  });
  while (!reader_waiting.load(std::memory_order_acquire)) {
    std::this_thread::yield();
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(10));
  EXPECT_EQ(mocktail_bionic_pthread_rwlock_unlock(&guest_storage), 0);
  reader.join();
  EXPECT_EQ(0, __atomic_load_n(state, __ATOMIC_RELAXED));
  EXPECT_EQ(mocktail_bionic_pthread_rwlock_destroy(&guest_storage), 0);
}

TEST(BionicRwlockRuntimeTest, ConcurrentReadersAndWritersStressNoLostWakes) {
  pthread_rwlock_t guest_storage{};
  ASSERT_EQ(mocktail_bionic_pthread_rwlock_init(&guest_storage, nullptr), 0);

  constexpr int kReaders = 4;
  constexpr int kWriters = 2;
  constexpr int kWriterIterations = 1500;
  std::uint64_t shared_a = 0;
  std::uint64_t shared_b = 0;
  std::atomic<int> active_writers{0};
  std::atomic<int> active_readers{0};
  std::atomic<bool> stop_readers{false};

  std::vector<std::thread> readers;
  readers.reserve(kReaders);
  for (int i = 0; i < kReaders; ++i) {
    readers.emplace_back([&] {
      while (!stop_readers.load(std::memory_order_acquire)) {
        ASSERT_EQ(mocktail_bionic_pthread_rwlock_rdlock(&guest_storage), 0);
        EXPECT_EQ(0, active_writers.load(std::memory_order_acquire));
        active_readers.fetch_add(1, std::memory_order_acq_rel);
        EXPECT_EQ(shared_a, shared_b);
        active_readers.fetch_sub(1, std::memory_order_acq_rel);
        ASSERT_EQ(mocktail_bionic_pthread_rwlock_unlock(&guest_storage), 0);
      }
    });
  }

  std::vector<std::thread> writers;
  writers.reserve(kWriters);
  for (int i = 0; i < kWriters; ++i) {
    writers.emplace_back([&] {
      for (int iter = 0; iter < kWriterIterations; ++iter) {
        ASSERT_EQ(mocktail_bionic_pthread_rwlock_wrlock(&guest_storage), 0);
        EXPECT_EQ(0, active_readers.load(std::memory_order_acquire));
        EXPECT_EQ(1, active_writers.fetch_add(1, std::memory_order_acq_rel) + 1);
        ++shared_a;
        ++shared_b;
        EXPECT_EQ(0, active_writers.fetch_sub(1, std::memory_order_acq_rel) - 1);
        ASSERT_EQ(mocktail_bionic_pthread_rwlock_unlock(&guest_storage), 0);
      }
    });
  }

  for (auto& w : writers) {
    w.join();
  }
  stop_readers.store(true, std::memory_order_release);
  for (auto& r : readers) {
    r.join();
  }

  EXPECT_EQ(static_cast<std::uint64_t>(kWriters * kWriterIterations), shared_a);
  EXPECT_EQ(shared_a, shared_b);
  EXPECT_EQ(0, *reinterpret_cast<int*>(&guest_storage));
  EXPECT_EQ(mocktail_bionic_pthread_rwlock_destroy(&guest_storage), 0);
}

TEST(BionicRwlockRuntimeTest, SupportsZeroInitializedGuestLock) {
  pthread_rwlock_t guest_storage{};
  EXPECT_EQ(mocktail_bionic_pthread_rwlock_wrlock(&guest_storage), 0);
  EXPECT_EQ(mocktail_bionic_pthread_rwlock_unlock(&guest_storage), 0);
  EXPECT_EQ(mocktail_bionic_pthread_rwlock_destroy(&guest_storage), 0);
}

}  // namespace
