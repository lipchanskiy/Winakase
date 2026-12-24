#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include "record.h"

#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <audioclient.h>
#include <d3d11.h>
#include <codecapi.h>
#include <mfapi.h>
#include <icodecapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mmdeviceapi.h>
#include <mmsystem.h>
#include <wincodec.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace winakase {
namespace {

using winrt::check_hresult;
using winrt::com_ptr;

constexpr LONGLONG kSecond = 10'000'000; // Media Foundation's 100 ns
constexpr int kRate = 48000, kChannels = 2;
constexpr int kFps = 30;

LONGLONG now() {
  static LARGE_INTEGER frequency = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return LONGLONG(double(t.QuadPart) * double(kSecond) / double(frequency.QuadPart));
}

// What plays (loopback) or what a microphone hears, as 48 kHz stereo.
class Sound {
public:
  bool open(bool loopback) {
    com_ptr<IMMDeviceEnumerator> devices;
    com_ptr<IMMDevice> device;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(devices.put()))) ||
        FAILED(devices->GetDefaultAudioEndpoint(loopback ? eRender : eCapture, eConsole, device.put())) ||
        FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, mClient.put_void())))
      return false;
    WAVEFORMATEX format{WAVE_FORMAT_PCM, kChannels, kRate, kRate * kChannels * 2, kChannels * 2, 16, 0};
    const DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY | (loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0);
    return SUCCEEDED(mClient->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, kSecond / 2, 0, &format, nullptr)) &&
           SUCCEEDED(mClient->GetService(IID_PPV_ARGS(mCapture.put()))) && SUCCEEDED(mClient->Start());
  }
  void discard() { mWaiting.clear(); }
  void pump() {
    UINT32 packet = 0;
    while (mCapture && SUCCEEDED(mCapture->GetNextPacketSize(&packet)) && packet) {
      BYTE* data = nullptr;
      UINT32 frames = 0;
      DWORD flags = 0;
      if (FAILED(mCapture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
      const auto* samples = reinterpret_cast<const int16_t*>(data);
      for (UINT32 i = 0; i < frames * kChannels; i++) mWaiting.push_back(flags & AUDCLNT_BUFFERFLAGS_SILENT ? int16_t(0) : samples[i]);
      mCapture->ReleaseBuffer(frames);
    }
    // Its clock runs a little ahead of ours: never more than 0.4 s behind.
    while (mWaiting.size() > size_t(kRate * kChannels * 2 / 5)) mWaiting.pop_front();
  }
  // Nothing comes while nothing plays: the rest stays silence.
  void mixInto(std::vector<int>& out) {
    const size_t n = (std::min)(out.size(), mWaiting.size()) / kChannels * kChannels;
    for (size_t i = 0; i < n; i++) out[i] += mWaiting[i];
    mWaiting.erase(mWaiting.begin(), mWaiting.begin() + ptrdiff_t(n));
  }

private:
  com_ptr<IAudioClient> mClient;
  com_ptr<IAudioCaptureClient> mCapture;
  std::deque<int16_t> mWaiting;
};

struct Part {
  int x, y, width, height; // in the monitor
  int shrink;              // 2 where the picture is larger than encoders take
  int outWidth, outHeight;
};

com_ptr<IMFSample> sampleOf(DWORD size, LONGLONG at, LONGLONG duration, const std::function<void(BYTE*)>& fill) {
  com_ptr<IMFMediaBuffer> buffer;
  com_ptr<IMFSample> sample;
  check_hresult(MFCreateMemoryBuffer(size, buffer.put()));
  BYTE* data = nullptr;
  check_hresult(buffer->Lock(&data, nullptr, nullptr));
  fill(data);
  buffer->Unlock();
  buffer->SetCurrentLength(size);
  check_hresult(MFCreateSample(sample.put()));
  sample->AddBuffer(buffer.get());
  sample->SetSampleTime(at);
  sample->SetSampleDuration(duration);
  return sample;
}

void copyPart(const D3D11_MAPPED_SUBRESOURCE& from, const Part& p, BYTE* to) {
  for (int y = 0; y < p.outHeight; y++) {
    const BYTE* row = static_cast<const BYTE*>(from.pData) + size_t(from.RowPitch) * size_t(y * p.shrink);
    BYTE* out = to + size_t(y) * size_t(p.outWidth) * 4;
    if (p.shrink == 1) {
      memcpy(out, row, size_t(p.outWidth) * 4);
      continue;
    }
    const BYTE* below = row + from.RowPitch;
    for (int x = 0; x < p.outWidth * 4; x++) {
      const int at = x / 4 * 8 + x % 4;
      out[x] = BYTE((row[at] + row[at + 4] + below[at] + below[at + 4]) / 4);
    }
  }
}

void savePicture(const std::vector<BYTE>& pixels, int width, int height, const wchar_t* path) {
  com_ptr<IWICImagingFactory> factory;
  com_ptr<IWICStream> stream;
  com_ptr<IWICBitmapEncoder> encoder;
  com_ptr<IWICBitmapFrameEncode> frame;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.put()))) || FAILED(factory->CreateStream(stream.put())) ||
      FAILED(stream->InitializeFromFilename(path, GENERIC_WRITE)) || FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put())) ||
      FAILED(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache)) || FAILED(encoder->CreateNewFrame(frame.put(), nullptr)))
    return;
  frame->Initialize(nullptr);
  frame->SetSize(UINT(width), UINT(height));
  WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA; // a screen is opaque throughout
  frame->SetPixelFormat(&format);
  if (format != GUID_WICPixelFormat32bppBGRA) return;
  frame->WritePixels(UINT(height), UINT(width) * 4, UINT(pixels.size()), const_cast<BYTE*>(pixels.data()));
  frame->Commit();
  encoder->Commit();
}

com_ptr<IMFMediaType> videoType(const GUID& subtype, const Part& p) {
  com_ptr<IMFMediaType> type;
  check_hresult(MFCreateMediaType(type.put()));
  type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
  type->SetGUID(MF_MT_SUBTYPE, subtype);
  type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
  MFSetAttributeSize(type.get(), MF_MT_FRAME_SIZE, UINT32(p.outWidth), UINT32(p.outHeight));
  MFSetAttributeRatio(type.get(), MF_MT_FRAME_RATE, kFps, 1);
  MFSetAttributeRatio(type.get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
  return type;
}

com_ptr<IMFMediaType> audioType(const GUID& subtype) {
  com_ptr<IMFMediaType> type;
  check_hresult(MFCreateMediaType(type.put()));
  type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
  type->SetGUID(MF_MT_SUBTYPE, subtype);
  type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
  type->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kRate);
  type->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, kChannels);
  return type;
}

void record(const wchar_t* file, const wchar_t* thumbnail, RECT area, bool desktop, bool microphone) {
  namespace wgc = winrt::Windows::Graphics::Capture;
  namespace wgd = winrt::Windows::Graphics::DirectX;
  const HMONITOR monitor = MonitorFromPoint({(area.left + area.right) / 2, (area.top + area.bottom) / 2}, MONITOR_DEFAULTTONEAREST);
  MONITORINFO info{sizeof(info)};
  GetMonitorInfoW(monitor, &info);
  IntersectRect(&area, &area, &info.rcMonitor);
  Part part{area.left - info.rcMonitor.left, area.top - info.rcMonitor.top, area.right - area.left, area.bottom - area.top, 1, 0, 0};
  if (part.width > 4096 || part.height > 2304) part.shrink = 2;
  part.outWidth = part.width / part.shrink & ~1; // the encoder's 4:2:0 wants even sizes
  part.outHeight = part.height / part.shrink & ~1;
  if (part.outWidth < 64 || part.outHeight < 64) throw winrt::hresult_error(E_INVALIDARG, L"too small a part of the screen");

  com_ptr<ID3D11Device> device;
  com_ptr<ID3D11DeviceContext> context;
  HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, device.put(), nullptr, context.put());
  if (FAILED(hr)) check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, device.put(), nullptr, context.put()));
  wgd::Direct3D11::IDirect3DDevice captureDevice{nullptr};
  check_hresult(CreateDirect3D11DeviceFromDXGIDevice(device.as<IDXGIDevice>().get(), reinterpret_cast<IInspectable**>(winrt::put_abi(captureDevice))));
  wgc::GraphicsCaptureItem item{nullptr};
  check_hresult(winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>()->CreateForMonitor(
      monitor, winrt::guid_of<wgc::GraphicsCaptureItem>(), winrt::put_abi(item)));
  auto pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(captureDevice, wgd::DirectXPixelFormat::B8G8R8A8UIntNormalized, 2, item.Size());
  auto session = pool.CreateCaptureSession(item);
  try {
    // Windows 11 can leave out its yellow frame where that is allowed.
    if (winrt::Windows::Foundation::Metadata::ApiInformation::IsPropertyPresent(L"Windows.Graphics.Capture.GraphicsCaptureSession", L"IsBorderRequired"))
      session.IsBorderRequired(false);
  } catch (const winrt::hresult_error&) {
  }

  D3D11_TEXTURE2D_DESC desc{};
  desc.Width = UINT(part.width);
  desc.Height = UINT(part.height);
  desc.MipLevels = desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_STAGING;
  desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  com_ptr<ID3D11Texture2D> readable;
  check_hresult(device->CreateTexture2D(&desc, nullptr, readable.put()));

  com_ptr<IMFAttributes> options;
  com_ptr<IMFSinkWriter> writer;
  MFCreateAttributes(options.put(), 2);
  options->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
  check_hresult(MFCreateSinkWriterFromURL(file, nullptr, options.get(), writer.put()));
  DWORD video = 0, audio = 0;
  auto h264 = videoType(MFVideoFormat_H264, part);
  h264->SetUINT32(MF_MT_AVG_BITRATE, UINT32((std::clamp)(double(part.outWidth) * part.outHeight * kFps * 0.12, 2e6, 30e6)));
  check_hresult(writer->AddStream(h264.get(), &video));
  auto rgb = videoType(MFVideoFormat_RGB32, part);
  rgb->SetUINT32(MF_MT_DEFAULT_STRIDE, UINT32(part.outWidth * 4)); // the top row first
  check_hresult(writer->SetInputMediaType(video, rgb.get(), nullptr));

  std::vector<Sound> sounds;
  for (const bool loopback : {true, false}) {
    if (!(loopback ? desktop : microphone)) continue;
    Sound sound;
    if (sound.open(loopback)) sounds.push_back(std::move(sound));
    else std::fprintf(stderr, "no %s sound\n", loopback ? "desktop" : "microphone");
  }
  if (!sounds.empty()) {
    auto aac = audioType(MFAudioFormat_AAC);
    aac->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);
    check_hresult(writer->AddStream(aac.get(), &audio));
    auto pcm = audioType(MFAudioFormat_PCM);
    pcm->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, kChannels * 2);
    pcm->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kRate * kChannels * 2);
    check_hresult(writer->SetInputMediaType(audio, pcm.get(), nullptr));
  }
  // By quality, not a steady rate: a screen that stands still takes next to nothing.
  com_ptr<ICodecAPI> codec;
  if (SUCCEEDED(writer->GetServiceForStream(video, GUID_NULL, IID_PPV_ARGS(codec.put())))) {
    VARIANT value{};
    value.vt = VT_UI4;
    value.ulVal = eAVEncCommonRateControlMode_Quality;
    if (SUCCEEDED(codec->SetValue(&CODECAPI_AVEncCommonRateControlMode, &value))) {
      value.ulVal = 75;
      codec->SetValue(&CODECAPI_AVEncCommonQuality, &value);
    }
  }
  check_hresult(writer->BeginWriting());

  static std::atomic<bool> stop{false};
  std::thread([] {
    char c;
    DWORD got = 0;
    ReadFile(GetStdHandle(STD_INPUT_HANDLE), &c, 1, &got, nullptr); // a line, or the shell is gone
    stop = true;
  }).detach();

  session.StartCapture();
  timeBeginPeriod(1);
  std::vector<BYTE> picture(size_t(part.outWidth) * size_t(part.outHeight) * 4);
  bool seen = false, told = false;
  LONGLONG start = 0, lastVideo = -kSecond, soundFrames = 0;
  const LONGLONG opened = now();
  for (LONGLONG tick = now(); !stop; tick += kSecond / kFps) {
    if (const LONGLONG wait = tick - now(); wait > 0) Sleep(DWORD(wait / 10000));
    else if (wait < -kSecond / 5) tick = now(); // fell behind: go on from here
    wgc::Direct3D11CaptureFrame frame{nullptr};
    while (auto next = pool.TryGetNextFrame()) frame = next;
    bool fresh = false;
    if (frame) {
      com_ptr<ID3D11Texture2D> texture;
      auto access = frame.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
      check_hresult(access->GetInterface(IID_PPV_ARGS(texture.put())));
      D3D11_TEXTURE2D_DESC whole{};
      texture->GetDesc(&whole);
      // A monitor that changed its size: what is left of the part.
      if (int(whole.Width) >= part.x + part.width && int(whole.Height) >= part.y + part.height) {
        const D3D11_BOX box{UINT(part.x), UINT(part.y), 0, UINT(part.x + part.width), UINT(part.y + part.height), 1};
        context->CopySubresourceRegion(readable.get(), 0, 0, 0, 0, texture.get(), 0, &box);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check_hresult(context->Map(readable.get(), 0, D3D11_MAP_READ, 0, &mapped));
        copyPart(mapped, part, picture.data());
        context->Unmap(readable.get(), 0);
        fresh = seen = true;
      }
      frame.Close();
    }
    if (!seen) {
      if (now() - opened > 5 * kSecond) throw winrt::hresult_error(E_FAIL, L"no picture of the screen");
      continue;
    }
    if (!start) {
      start = now();
      for (Sound& s : sounds) s.pump(), s.discard();
    }
    const LONGLONG at = now() - start;
    if (fresh || at - lastVideo > kSecond / 4) {
      const auto sample = sampleOf(DWORD(picture.size()), at, kSecond / kFps, [&](BYTE* to) { memcpy(to, picture.data(), picture.size()); });
      check_hresult(writer->WriteSample(video, sample.get()));
      lastVideo = at;
    }
    if (!sounds.empty()) {
      for (Sound& s : sounds) s.pump();
      // A little behind the clock, by when what was played has arrived.
      const LONGLONG due = (at - kSecond / 10) * kRate / kSecond - soundFrames;
      if (due >= kRate / 50) {
        std::vector<int> mixed(size_t(due) * kChannels);
        for (Sound& s : sounds) s.mixInto(mixed);
        const auto sample = sampleOf(DWORD(mixed.size() * 2), soundFrames * kSecond / kRate, due * kSecond / kRate, [&](BYTE* to) {
          auto* out = reinterpret_cast<int16_t*>(to);
          for (size_t i = 0; i < mixed.size(); i++) out[i] = int16_t((std::clamp)(mixed[i], -32768, 32767));
        });
        check_hresult(writer->WriteSample(audio, sample.get()));
        soundFrames += due;
      }
    }
    if (!told) {
      told = true;
      savePicture(picture, part.outWidth, part.outHeight, thumbnail);
      std::puts("recording");
      std::fflush(stdout);
    }
  }
  timeEndPeriod(1);
  session.Close();
  pool.Close();
  check_hresult(writer->Finalize());
}

} // namespace

int recordMain(int argc, wchar_t** argv) {
  if (argc < 8) return 2;
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  const RECT area{_wtoi(argv[4]), _wtoi(argv[5]), _wtoi(argv[4]) + _wtoi(argv[6]), _wtoi(argv[5]) + _wtoi(argv[7])};
  bool desktop = false, microphone = false;
  for (int i = 8; i < argc; i++) {
    desktop |= !wcscmp(argv[i], L"desktop");
    microphone |= !wcscmp(argv[i], L"microphone");
  }
  int code = 0;
  try {
    winrt::init_apartment();
    check_hresult(MFStartup(MF_VERSION));
    record(argv[2], argv[3], area, desktop, microphone);
  } catch (const winrt::hresult_error& e) {
    std::fprintf(stderr, "0x%08lx %ls\n", static_cast<unsigned long>(e.code().value), e.message().c_str());
    code = 1;
  }
  std::fflush(stderr);
  // Drivers' threads may still be at work: nothing of ours is.
  TerminateProcess(GetCurrentProcess(), UINT(code));
  return code;
}

} // namespace winakase
