#include <ole2.h>
#include <winrt/base.h>

#include "webcam.h"

#include <windows.h>
#include <windowsx.h>
#include <cfgmgr32.h>
#include <ks.h>
#include <ksmedia.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>

namespace winakase {
namespace {

using winrt::check_hresult;
using winrt::com_ptr;

constexpr UINT WM_FRAME = WM_APP + 1, WM_SIZE_NAMED = WM_APP + 2;
constexpr const char* kSizes[] = {"small", "medium", "large", "smaller", "larger", "reset"};

std::mutex gLock;
std::vector<BYTE> gPicture; // 32-bit, the top row first
int gWidth = 0, gHeight = 0;
RECT gPart{};

std::vector<com_ptr<IMFActivate>> devices() {
  std::vector<com_ptr<IMFActivate>> found;
  com_ptr<IMFAttributes> what;
  if (FAILED(MFCreateAttributes(what.put(), 2))) return found;
  what->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
  // Leaves out the infrared one of Windows Hello.
  what->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_CATEGORY, KSCATEGORY_VIDEO_CAMERA);
  IMFActivate** list = nullptr;
  UINT32 count = 0;
  if (FAILED(MFEnumDeviceSources(what.get(), &list, &count))) return found;
  for (UINT32 i = 0; i < count; i++) found.emplace_back(list[i], winrt::take_ownership_from_abi);
  CoTaskMemFree(list);
  return found;
}

// omarchy-capture-webcam-resize: sizes in proportion to the recorded part, in its corner.
void place(HWND window, const std::string& size) {
  const int width = gPart.right - gPart.left, height = gPart.bottom - gPart.top;
  const int margin = MulDiv(40, int(GetDpiForWindow(window)), 96);
  int scale = height;
  if (const int room = width - 2 * margin; room > 0 && scale * 3 / 10 > room) scale = room * 10 / 3;
  const int heights[] = {(scale * 9 + 25) / 50, (scale + 2) / 4, (scale * 27 + 40) / 80};
  int widths[3];
  for (int i = 0; i < 3; i++) widths[i] = (heights[i] * 8 + 4) / 9;
  RECT now{};
  GetWindowRect(window, &now);
  int n = size == "small" ? 0 : size == "large" ? 2 : 1;
  if (size == "smaller") {
    for (n = 2; n > 0 && widths[n] >= now.right - now.left; n--) {}
  } else if (size == "larger") {
    for (n = 0; n < 2 && widths[n] <= now.right - now.left; n++) {}
  }
  const int x = (std::max)(int(gPart.right) - widths[n] - margin, int(gPart.left) + margin);
  const int y = (std::max)(int(gPart.bottom) - heights[n] - margin, int(gPart.top) + margin);
  SetWindowPos(window, HWND_TOPMOST, x, y, widths[n], heights[n], SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void paint(HWND window) {
  PAINTSTRUCT ps;
  HDC dc = BeginPaint(window, &ps);
  RECT to{};
  GetClientRect(window, &to);
  std::lock_guard lock(gLock);
  if (gWidth && gHeight) {
    int width = (std::min)(gWidth, gHeight * 8 / 9);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), gWidth, -gHeight, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    SetStretchBltMode(dc, HALFTONE);
    SetBrushOrgEx(dc, 0, 0, nullptr);
    StretchDIBits(dc, 0, 0, to.right, to.bottom, (gWidth - width) / 2, 0, width, gHeight, gPicture.data(), &info, DIB_RGB_COLORS, SRCCOPY);
  } else {
    FillRect(dc, &to, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
  }
  EndPaint(window, &ps);
}

LRESULT CALLBACK proc(HWND window, UINT message, WPARAM w, LPARAM l) {
  static bool told = false;
  switch (message) {
  case WM_NCHITTEST: return HTCAPTION; // it can be dragged elsewhere
  case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
  case WM_ERASEBKGND: return 1;
  case WM_PAINT: paint(window); return 0;
  case WM_SIZE_NAMED: place(window, kSizes[w]); return 0;
  case WM_FRAME:
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    if (!told) {
      told = true;
      std::puts("ready");
      std::fflush(stdout);
    }
    return 0;
  case WM_DESTROY: PostQuitMessage(int(w)); return 0;
  }
  return DefWindowProcW(window, message, w, l);
}

// Enough for the largest overlay first, at a film's rate or better.
void chooseFormat(IMFSourceReader* reader) {
  const DWORD stream = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
  com_ptr<IMFMediaType> best;
  int bestRank = 99;
  for (DWORD i = 0;; i++) {
    com_ptr<IMFMediaType> type;
    if (FAILED(reader->GetNativeMediaType(stream, i, type.put()))) break;
    UINT32 width = 0, height = 0, rate = 0, per = 1;
    MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &width, &height);
    MFGetAttributeRatio(type.get(), MF_MT_FRAME_RATE, &rate, &per);
    int rank = width == 1280 && height == 720 ? 0 : width == 1920 && height == 1080 ? 1 : width == 640 && height == 360 ? 2 : 10;
    if (!per || rate / per < 24) rank += 20;
    if (rank < bestRank) bestRank = rank, best = type;
  }
  if (best && bestRank < 10) reader->SetCurrentMediaType(stream, nullptr, best.get());
  com_ptr<IMFMediaType> rgb;
  check_hresult(MFCreateMediaType(rgb.put()));
  rgb->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
  rgb->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
  check_hresult(reader->SetCurrentMediaType(stream, nullptr, rgb.get()));
}

void take(const BYTE* top, LONG pitch, int width, int height) {
  std::lock_guard lock(gLock);
  gWidth = width, gHeight = height;
  gPicture.resize(size_t(width) * size_t(height) * 4);
  for (int y = 0; y < height; y++) memcpy(gPicture.data() + size_t(y) * size_t(width) * 4, top + ptrdiff_t(pitch) * y, size_t(width) * 4);
}

void film(IMFSourceReader* reader, HWND window, const std::atomic<bool>& stop) {
  const DWORD stream = DWORD(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
  UINT32 width = 0, height = 0;
  LONG stride = 0;
  const auto measure = [&] {
    com_ptr<IMFMediaType> type;
    check_hresult(reader->GetCurrentMediaType(stream, type.put()));
    check_hresult(MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &width, &height));
    UINT32 given = 0;
    stride = SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &given)) ? LONG(given) : LONG(width * 4);
  };
  measure();
  while (!stop) {
    com_ptr<IMFSample> sample;
    DWORD flags = 0;
    check_hresult(reader->ReadSample(stream, 0, nullptr, &flags, nullptr, sample.put()));
    if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) measure();
    if (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR)) throw winrt::hresult_error(E_FAIL, L"the camera stopped");
    if (!sample) continue;
    com_ptr<IMFMediaBuffer> buffer;
    check_hresult(sample->ConvertToContiguousBuffer(buffer.put()));
    BYTE* data = nullptr;
    LONG pitch = 0;
    DWORD size = 0;
    if (const auto flat = buffer.try_as<IMF2DBuffer>(); flat && SUCCEEDED(flat->Lock2D(&data, &pitch))) {
      take(data, pitch, int(width), int(height));
      flat->Unlock2D();
    } else {
      check_hresult(buffer->Lock(&data, nullptr, &size));
      if (size >= size_t(std::abs(stride)) * height) take(stride < 0 ? data + size_t(-stride) * (height - 1) : data, stride, int(width), int(height));
      buffer->Unlock();
    }
    PostMessageW(window, WM_FRAME, 0, 0);
  }
}

// Red at the top left, blue at the bottom right, a white line that moves.
void drawTest(HWND window, const std::atomic<bool>& stop) {
  std::vector<BYTE> pixels(640 * 360 * 4);
  for (int n = 0; !stop; n++) {
    for (int y = 0; y < 360; y++)
      for (int x = 0; x < 640; x++) {
        BYTE* p = pixels.data() + (y * 640 + x) * 4;
        const bool line = y == n * 4 % 360, first = x < 320 && y < 180, last = x >= 320 && y >= 180;
        p[0] = line || last ? 255 : 40, p[1] = line ? 255 : 40, p[2] = line || first ? 255 : 40, p[3] = 255;
      }
    take(pixels.data(), 640 * 4, 640, 360);
    PostMessageW(window, WM_FRAME, 0, 0);
    Sleep(33);
  }
}

} // namespace

std::vector<std::wstring> webcams() {
  std::vector<std::wstring> names;
  if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) return names;
  for (const auto& device : devices()) {
    wchar_t* name = nullptr;
    UINT32 length = 0;
    if (FAILED(device->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &length))) name = nullptr;
    names.push_back(name ? name : L"Camera");
    CoTaskMemFree(name);
  }
  MFShutdown();
  return names;
}

bool hasWebcam() {
  GUID kind = KSCATEGORY_VIDEO_CAMERA;
  ULONG length = 0; // of a list that ends with an empty string
  return CM_Get_Device_Interface_List_SizeW(&length, &kind, nullptr, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) == CR_SUCCESS && length > 1;
}

int webcamMain(int argc, wchar_t** argv) {
  if (argc < 8) return 2;
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  gPart = {_wtoi(argv[3]), _wtoi(argv[4]), _wtoi(argv[3]) + _wtoi(argv[5]), _wtoi(argv[4]) + _wtoi(argv[6])};
  const std::wstring which = argv[2], first = argv[7];
  int code = 0;
  try {
    winrt::init_apartment();
    check_hresult(MFStartup(MF_VERSION));
    com_ptr<IMFMediaSource> camera;
    com_ptr<IMFSourceReader> reader;
    if (which != L"test") {
      const auto all = devices();
      const size_t n = size_t(_wtoi(which.c_str()));
      if (n >= all.size()) throw winrt::hresult_error(E_FAIL, L"no camera");
      check_hresult(all[n]->ActivateObject(IID_PPV_ARGS(camera.put())));
      com_ptr<IMFAttributes> options;
      check_hresult(MFCreateAttributes(options.put(), 1));
      options->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
      check_hresult(MFCreateSourceReaderFromMediaSource(camera.get(), options.get(), reader.put()));
      chooseFormat(reader.get());
    }
    WNDCLASSW kind{};
    kind.lpfnWndProc = proc;
    kind.hInstance = GetModuleHandleW(nullptr);
    kind.hCursor = LoadCursorW(nullptr, IDC_SIZEALL);
    kind.lpszClassName = L"WebcamOverlay";
    RegisterClassW(&kind);
    // Made on the recorded monitor: its scale is the margin's.
    HWND window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kind.lpszClassName, L"WebcamOverlay", WS_POPUP,
                                  (gPart.left + gPart.right) / 2, (gPart.top + gPart.bottom) / 2, 1, 1, nullptr, nullptr, kind.hInstance, nullptr);
    winrt::check_pointer(window);
    place(window, first == L"small" ? "small" : first == L"large" ? "large" : "medium");

    static std::atomic<bool> stop{false};
    std::thread([window] {
      std::string line;
      char c;
      DWORD got = 0;
      while (ReadFile(GetStdHandle(STD_INPUT_HANDLE), &c, 1, &got, nullptr) && got) {
        if (c != '\n') {
          line += c;
          continue;
        }
        for (WPARAM i = 0; i < std::size(kSizes); i++)
          if (line == kSizes[i]) PostMessageW(window, WM_SIZE_NAMED, i, 0);
        line.clear();
      }
      stop = true;
      PostMessageW(window, WM_CLOSE, 0, 0);
    }).detach();
    std::atomic<bool> failed{false};
    std::thread pictures([&] {
      try {
        winrt::init_apartment();
        if (reader) film(reader.get(), window, stop);
        else drawTest(window, stop);
      } catch (const winrt::hresult_error& e) {
        if (stop) return;
        std::fprintf(stderr, "0x%08lx %ls\n", static_cast<unsigned long>(e.code().value), e.message().c_str());
        failed = true;
        PostMessageW(window, WM_CLOSE, 0, 0);
      }
    });
    for (MSG message; GetMessageW(&message, nullptr, 0, 0) > 0;) DispatchMessageW(&message);
    stop = true;
    // The read under way ends with the next picture; shutting the camera down during it hangs.
    // A camera that gives none is turned off by the end of the process.
    if (WaitForSingleObject(pictures.native_handle(), 1000) == WAIT_OBJECT_0) {
      pictures.join();
      reader = nullptr;
      if (camera) camera->Shutdown();
    } else {
      pictures.detach();
    }
    code = failed ? 1 : 0;
  } catch (const winrt::hresult_error& e) {
    std::fprintf(stderr, "0x%08lx %ls\n", static_cast<unsigned long>(e.code().value), e.message().c_str());
    code = 1;
  }
  std::fflush(stderr);
  TerminateProcess(GetCurrentProcess(), UINT(code)); // as the recorder: drivers' threads may still be at work
  return code;
}

} // namespace winakase
