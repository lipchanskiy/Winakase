#pragma once

// Many small files at once: Windows' antivirus looks at each as it is written, and one
// after another that is what a start after an update waits for.

#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>

namespace winakase {

// Calls work(i) for 0 <= i < count on several threads. False when any call was; the rest
// are then left out.
template <typename Work>
bool inParallel(qsizetype count, Work work) {
  std::atomic<qsizetype> next{0};
  std::atomic<bool> ok{true};
  const auto run = [&] {
    for (qsizetype i; ok && (i = next++) < count;)
      if (!work(i)) ok = false;
  };
  const qsizetype wanted = std::clamp<qsizetype>(qsizetype(std::thread::hardware_concurrency()) * 2, 4, 16);
  std::vector<std::thread> threads;
  for (qsizetype i = 1; i < std::min(wanted, count); i++) threads.emplace_back(run);
  run();
  for (auto& thread : threads) thread.join();
  return ok;
}

} // namespace winakase
