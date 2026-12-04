#include "compat/bionic_semaphore_runtime.h"

#include <gtest/gtest.h>

#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

namespace {

TEST(BionicSemaphoreRuntimeTest, WaiterReleasedByPost) {
  alignas(sem_t) std::array<unsigned char, sizeof(sem_t)> guest_storage{};
  auto* semaphore = reinterpret_cast<sem_t*>(guest_storage.data());

  ASSERT_EQ(mocktail_bionic_sem_init(semaphore, 0, 0), 0);
  std::atomic<bool> released{false};
  std::thread waiter([&] {
    EXPECT_EQ(mocktail_bionic_sem_wait(semaphore), 0);
    released.store(true, std::memory_order_release);
  });

  EXPECT_FALSE(released.load(std::memory_order_acquire));
  EXPECT_EQ(mocktail_bionic_sem_post(semaphore), 0);
  waiter.join();
  EXPECT_TRUE(released.load(std::memory_order_acquire));
  EXPECT_EQ(mocktail_bionic_sem_destroy(semaphore), 0);
}

TEST(BionicSemaphoreRuntimeTest, SemPostWakesRawGuestFutexWait) {
  sem_t guest_storage{};
  ASSERT_EQ(mocktail_bionic_sem_init(&guest_storage, 0, 0), 0);

  auto* count = reinterpret_cast<unsigned*>(&guest_storage);
  // Bionic's waiter-present sentinel is -1 encoded in bits 31:1 (0xfffffffeu).
  constexpr unsigned kSemMinusOne = 0xfffffffeu;
  __atomic_store_n(count, kSemMinusOne, __ATOMIC_RELAXED);

  std::atomic<bool> waiting{false};
  std::atomic<int> raw_result{EINVAL};
  std::thread raw([&] {
    waiting.store(true, std::memory_order_release);
    raw_result.store(
        static_cast<int>(::syscall(SYS_futex, count, FUTEX_WAIT_PRIVATE,
                                   kSemMinusOne, nullptr, nullptr, 0)),
        std::memory_order_release);
  });
  while (!waiting.load(std::memory_order_acquire)) {
    std::this_thread::yield();
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  EXPECT_EQ(mocktail_bionic_sem_post(&guest_storage), 0);
  raw.join();
  EXPECT_EQ(0, raw_result.load(std::memory_order_acquire));
  EXPECT_EQ(mocktail_bionic_sem_destroy(&guest_storage), 0);
}

TEST(BionicSemaphoreRuntimeTest, SemPostWakesSingleWaiterNotThunderingHerd) {
  sem_t guest_storage{};
  ASSERT_EQ(mocktail_bionic_sem_init(&guest_storage, 0, 0), 0);

  constexpr int kWaiters = 4;
  std::atomic<int> entered{0};
  std::atomic<int> woken{0};
  std::vector<std::thread> waiters;
  waiters.reserve(kWaiters);
  for (int i = 0; i < kWaiters; ++i) {
    waiters.emplace_back([&] {
      entered.fetch_add(1, std::memory_order_acq_rel);
      EXPECT_EQ(mocktail_bionic_sem_wait(&guest_storage), 0);
      woken.fetch_add(1, std::memory_order_acq_rel);
    });
  }

  while (entered.load(std::memory_order_acquire) < kWaiters) {
    std::this_thread::yield();
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  EXPECT_EQ(0, woken.load(std::memory_order_acquire));

  EXPECT_EQ(mocktail_bionic_sem_post(&guest_storage), 0);
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  EXPECT_EQ(1, woken.load(std::memory_order_acquire));

  for (int i = 1; i < kWaiters; ++i) {
    EXPECT_EQ(mocktail_bionic_sem_post(&guest_storage), 0);
  }
  for (auto& w : waiters) {
    w.join();
  }
  EXPECT_EQ(kWaiters, woken.load(std::memory_order_acquire));
  EXPECT_EQ(mocktail_bionic_sem_destroy(&guest_storage), 0);
}

TEST(BionicSemaphoreRuntimeTest, MultiProducerMultiConsumerStressNoLostWakes) {
  sem_t guest_storage{};
  ASSERT_EQ(mocktail_bionic_sem_init(&guest_storage, 0, 0), 0);

  constexpr int kProducers = 4;
  constexpr int kConsumers = 4;
  constexpr int kPostsPerProducer = 1000;
  constexpr int kTotalPosts = kProducers * kPostsPerProducer;
  std::atomic<int> consumed{0};

  std::vector<std::thread> consumers;
  consumers.reserve(kConsumers);
  for (int i = 0; i < kConsumers; ++i) {
    consumers.emplace_back([&] {
      for (int k = 0; k < kTotalPosts / kConsumers; ++k) {
        EXPECT_EQ(mocktail_bionic_sem_wait(&guest_storage), 0);
        consumed.fetch_add(1, std::memory_order_relaxed);
      }
    });
  }

  // Let consumers park first, then fire burst and interleaved posts.
  std::this_thread::sleep_for(std::chrono::milliseconds(15));

  std::vector<std::thread> producers;
  producers.reserve(kProducers);
  for (int i = 0; i < kProducers; ++i) {
    producers.emplace_back([&] {
      for (int k = 0; k < kPostsPerProducer; ++k) {
        EXPECT_EQ(mocktail_bionic_sem_post(&guest_storage), 0);
      }
    });
  }

  for (auto& p : producers) {
    p.join();
  }
  for (auto& c : consumers) {
    c.join();
  }

  EXPECT_EQ(kTotalPosts, consumed.load(std::memory_order_acquire));
  EXPECT_EQ(mocktail_bionic_sem_destroy(&guest_storage), 0);
}

TEST(BionicSemaphoreRuntimeTest, RejectsProcessSharedSemaphore) {
  sem_t guest_storage{};
  errno = 0;
  EXPECT_EQ(mocktail_bionic_sem_init(&guest_storage, 1, 0), -1);
  EXPECT_EQ(errno, EINVAL);
}

}  // namespace
