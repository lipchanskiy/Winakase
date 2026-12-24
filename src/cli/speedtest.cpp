// Omarchy's two speed tests. The network's asks the same service as Omarchy's own client
// (github.com/omacom/omarchy-speedtest) in the same way: eight connections, five seconds.

#include "own.h"

#include <windows.h>

#include <bcrypt.h>
#include <winhttp.h>
#include <winioctl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <thread>

namespace winakase::own {

namespace {

using Clock = std::chrono::steady_clock;

double seconds(Clock::duration d) { return std::chrono::duration<double>(d).count(); }

std::string rateText(double rate) {
  char text[32];
  std::snprintf(text, sizeof text, rate < 10 ? "%.1f" : "%.0f", std::max(rate, 0.0));
  return text;
}

constexpr int kConnections = 8;
constexpr double kWindow = 5, kWarmUp = 6, kDrain = 3;

struct Shared {
  bool up = false;
  std::atomic<long long> bytes = 0;
  std::atomic<long long> opened = 0, ended = 0; // the window, in Clock's ticks
  std::atomic<int> ready = 0, failed = 0, finished = 0;
  std::atomic<bool> go = false, stop = false;
  std::mutex lock;
  std::string error;
};

long long ticks() { return Clock::now().time_since_epoch().count(); }
double since(long long from, long long to) { return seconds(Clock::duration(to - from)); }

struct Connection {
  Shared& shared;
  HINTERNET session = nullptr, host = nullptr;
  std::vector<char> buffer = std::vector<char>(256 * 1024);
  std::vector<char> zeros = std::vector<char>(8 << 20);

  explicit Connection(Shared& s) : shared(s) {
    // A session each: Windows shares connections within one.
    session = WinHttpOpen(L"speedtest-client/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!session) return;
    WinHttpSetTimeouts(session, int(kWarmUp * 1000), int(kWarmUp * 1000), 10000, 10000);
    host = WinHttpConnect(session, L"speed.omarchy.org", INTERNET_DEFAULT_HTTPS_PORT, 0);
  }
  ~Connection() {
    if (host) WinHttpCloseHandle(host);
    if (session) WinHttpCloseHandle(session);
  }

  // One request; `size` bytes come down or go up. Throws no more than a sentence.
  std::string request(const wchar_t* method, const std::wstring& path, DWORD expected, DWORD size, bool measured) {
    const bool sends = !wcscmp(method, L"POST");
    const HINTERNET request = WinHttpOpenRequest(host, method, path.c_str(), nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE);
    if (!request) return "cannot start a request";
    const std::wstring headers = std::wstring(L"Accept-Encoding: identity\r\nContent-Type: application/octet-stream\r\nX-Speedtest-Phase: ") + (measured ? L"measure" : L"warmup");
    std::string error;
    DWORD status = 0, length = sizeof status;
    if (!WinHttpSendRequest(request, headers.c_str(), DWORD(-1), sends ? zeros.data() : nullptr, sends ? size : 0, sends ? size : 0, 0) || !WinHttpReceiveResponse(request, nullptr)) {
      error = "the speed test service does not answer (" + std::to_string(GetLastError()) + ")";
    } else if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &length, nullptr) || status != expected) {
      error = "unexpected speed test response: " + std::to_string(status);
    } else {
      DWORD got = 0;
      while (WinHttpReadData(request, buffer.data(), DWORD(buffer.size()), &got) && got) {
        if (sends || !measured) continue;
        const long long now = ticks();
        long long none = 0;
        shared.opened.compare_exchange_strong(none, now);
        if (since(shared.opened, now) >= kWindow || shared.stop) break; // the rest is not wanted
        shared.bytes += got;
      }
      if (sends && measured) {
        shared.bytes += size;
        shared.ended = std::max<long long>(shared.ended, ticks());
      }
    }
    WinHttpCloseHandle(request);
    return error;
  }

  std::string probe() { return request(L"GET", L"/latency", 204, 0, false); }

  void run() {
    std::string error = host ? probe() : "no network";
    double latency = 0, rate = 0;
    DWORD size = 16 << 10;
    if (error.empty()) {
      const auto before = Clock::now();
      error = probe();
      latency = seconds(Clock::now() - before);
    }
    if (error.empty() && shared.up) {
      for (const DWORD next : {16 << 10, 64 << 10, 1 << 20, 8 << 20}) {
        const auto before = Clock::now();
        size = next;
        error = request(L"POST", L"/upload", 200, size, false);
        const double took = seconds(Clock::now() - before);
        rate = size / std::max(took - latency, 0.001);
        if (!error.empty() || took >= 0.25) break;
      }
    }
    if (!error.empty()) {
      const std::lock_guard guard(shared.lock);
      shared.error = error;
      shared.failed++;
      shared.finished++;
      return;
    }
    shared.ready++;
    while (!shared.go) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    const long long started = ticks();
    while (!shared.stop) {
      const double spent = shared.up ? since(started, ticks()) : shared.opened ? since(shared.opened, ticks()) : 0;
      if (spent >= kWindow) break;
      if (!shared.up) error = request(L"GET", L"/down?bytes=67108864", 200, 0, true);
      else {
        // A second's worth at most, and one size up at a time.
        const double budget = rate * std::max(std::min(kWindow - spent, 1.0) - latency, 0.0);
        const DWORD limit = size >= (1 << 20) ? 8 << 20 : size >= (64 << 10) ? 1 << 20 : 64 << 10;
        size = 16 << 10;
        for (const DWORD next : {64 << 10, 1 << 20, 8 << 20}) if (next <= limit && next <= budget) size = next;
        if (size > budget) break;
        const auto before = Clock::now();
        error = request(L"POST", L"/upload", 200, size, true);
        rate = size / std::max(seconds(Clock::now() - before) - latency, 0.001);
      }
      if (!error.empty()) {
        const std::lock_guard guard(shared.lock);
        shared.error = error;
        shared.failed++;
        break;
      }
    }
    shared.finished++;
  }
};

} // namespace

int speedTest(const Strings& args) {
  if (args.size() != 1 || (args[0] != L"down" && args[0] != L"up")) return fail("Usage: omarchy-network-speedtest [down|up]", 2);
  auto& shared = *new Shared; // outlives a connection that hangs
  shared.up = args[0] == L"up";
  std::vector<std::thread> threads;
  for (int i = 0; i < kConnections; i++) threads.emplace_back([&shared] { Connection(shared).run(); });
  const auto wait = [](const auto& until, double limit) {
    for (const auto begin = Clock::now(); !until() && seconds(Clock::now() - begin) < limit;) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  };
  wait([&] { return shared.ready + shared.failed == kConnections; }, kWarmUp);
  const auto leave = [&](int code) {
    std::fflush(stdout);
    std::fflush(stderr);
    ExitProcess(UINT(code));
  };
  if (!shared.ready) {
    const std::lock_guard guard(shared.lock);
    leave(fail("Speed test failed: " + (shared.error.empty() ? "the speed test service does not answer" : shared.error)));
  }
  const long long begin = ticks();
  if (shared.up) shared.opened = begin;
  shared.go = true;
  const int running = shared.ready;
  double rate = 0;
  for (;;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    const double open = shared.opened ? since(shared.opened, ticks()) : 0;
    const bool over = shared.finished >= shared.failed && shared.finished >= running;
    if (!shared.opened && (since(begin, ticks()) > kDrain || over)) {
      const std::lock_guard guard(shared.lock);
      leave(fail("Speed test failed: " + (shared.error.empty() ? "the first byte took too long" : shared.error)));
    }
    if (over || open >= kWindow + (shared.up ? kDrain : 0.3)) break;
    if (!shared.opened) continue;
    rate = double(shared.bytes) * 8 / 1e6 / std::clamp(open, 0.1, shared.up ? 1e9 : kWindow);
    print(rateText(rate) + "\n");
  }
  shared.stop = true;
  // Uploads take as long as the last answer; downloads are cut when the window closes.
  const double took = shared.up ? since(shared.opened, shared.ended ? shared.ended.load() : ticks()) : std::min(since(shared.opened, ticks()), kWindow);
  if (!shared.bytes) leave(fail("Speed test failed: " + (shared.error.empty() ? "nothing came through" : shared.error)));
  print(rateText(double(shared.bytes) * 8 / 1e6 / std::max(took, 0.1)) + "\n");
  leave(0);
  return 0;
}

// ---------------------------------------------------------------- the disk

int diskTest(const Strings& args) {
  if (args.size() > 1) return fail("Usage: omarchy-disk-speedtest [target-dir]", 2);
  wchar_t folder[MAX_PATH] = {}, volume[MAX_PATH] = {}, limit[16] = {};
  if (args.empty()) GetTempPathW(MAX_PATH, folder);
  else GetFullPathNameW(args[0].c_str(), MAX_PATH, folder, nullptr);
  if (const DWORD a = GetFileAttributesW(folder); a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY)) return fail("Usage: omarchy-disk-speedtest [target-dir]", 2);
  constexpr int kFiles = 4;
  constexpr DWORD kChunk = 4 << 20;
  constexpr long long kSize = 256ll << 20;
  double length = 8;
  if (GetEnvironmentVariableW(L"WINAKASE_DISK_TEST_SECONDS", limit, 16)) length = std::max(_wtof(limit), 1.0); // tests spare the disk
  ULARGE_INTEGER free{};
  if (!GetDiskFreeSpaceExW(folder, &free, nullptr, nullptr) || free.QuadPart < ULONGLONG(kFiles * kSize * 2)) return fail("Need at least 2048MB free on " + utf8(folder));

  std::string name = "disk";
  if (GetVolumePathNameW(folder, volume, MAX_PATH) && volume[1] == L':') {
    const HANDLE disk = CreateFileW((std::wstring(L"\\\\.\\") + volume[0] + L":").c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    STORAGE_PROPERTY_QUERY query{StorageDeviceProperty, PropertyStandardQuery, {0}};
    char about[1024] = {};
    DWORD got = 0;
    if (disk != INVALID_HANDLE_VALUE) {
      const auto* device = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(about);
      if (DeviceIoControl(disk, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof query, about, sizeof about - 1, &got, nullptr) && device->ProductIdOffset) name = about + device->ProductIdOffset;
      CloseHandle(disk);
    }
    while (!name.empty() && name.back() == ' ') name.pop_back();
  }
  print("disk " + name + "\n");

  // Past Windows' cache, with bytes no drive can press together. The files go with the program.
  HANDLE files[kFiles];
  auto* data = static_cast<unsigned char*>(VirtualAlloc(nullptr, size_t(kChunk) * (kFiles + 1), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
  if (!data || BCryptGenRandom(nullptr, data, kChunk, BCRYPT_USE_SYSTEM_PREFERRED_RNG)) return fail("Disk test failed: no memory");
  for (int i = 0; i < kFiles; i++) {
    const std::wstring path = std::wstring(folder) + (folder[wcslen(folder) - 1] == L'\\' ? L"" : L"\\") + L"disk-speedtest-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(i) + L".dat";
    files[i] = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (files[i] == INVALID_HANDLE_VALUE) return fail("Direct disk I/O is not available on " + utf8(folder));
  }
  std::atomic<long long> done = 0;
  std::atomic<bool> stop = false, broken = false;
  // Whole files when `once`, else round and round until told.
  const auto work = [&](int i, bool write, bool once) {
    for (long long at = 0; !stop; at += kChunk) {
      if (at == kSize) {
        if (once) return;
        at = 0;
      }
      LARGE_INTEGER to;
      to.QuadPart = at;
      DWORD got = 0;
      SetFilePointerEx(files[i], to, nullptr, FILE_BEGIN);
      if (!(write ? WriteFile(files[i], data, kChunk, &got, nullptr) : ReadFile(files[i], data + size_t(kChunk) * size_t(i + 1), kChunk, &got, nullptr)) || got != kChunk) {
        broken = true;
        return;
      }
      done += got;
    }
  };
  std::vector<std::thread> threads;
  const auto finish = [&] {
    for (auto& t : threads) t.join();
    threads.clear();
  };
  for (int i = 0; i < kFiles; i++) threads.emplace_back(work, i, true, true);
  finish();
  for (const bool write : {false, true}) {
    if (broken) return fail("Disk test failed before finishing");
    const std::string phase = write ? "write " : "read ";
    done = 0;
    stop = false;
    for (int i = 0; i < kFiles; i++) threads.emplace_back(work, i, write, false);
    const auto begin = Clock::now();
    auto last = begin, steady = begin;
    long long before = 0, base = 0, now = 0;
    for (int second = 1; second <= int(length) && !broken; second++) {
      std::this_thread::sleep_until(begin + std::chrono::seconds(second));
      const auto at = Clock::now();
      now = done;
      print(phase + rateText(double(now - before) / 1e6 / seconds(at - last)) + "\n");
      if (second == 1) steady = at, base = now; // the first second warms up
      before = now;
      last = at;
    }
    stop = true;
    finish();
    if (last > steady) print(phase + rateText(double(now - base) / 1e6 / seconds(last - steady)) + "\n");
  }
  return broken ? fail("Disk test failed before finishing") : 0;
}

} // namespace winakase::own
