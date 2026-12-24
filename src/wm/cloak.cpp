#include "cloak.h"

#include <QtGlobal>

#include <dwmapi.h>
#include <inspectable.h>
#include <objectarray.h>
#include <servprov.h>

namespace winakase::wm {
namespace {

const CLSID kImmersiveShell = {0xC2F03A33, 0x21F5, 0x47FA, {0xB4, 0xBB, 0x15, 0x63, 0x62, 0xA2, 0xF2, 0x39}};
const IID kViewCollectionIid = {0x1841C6D7, 0x4F9D, 0x42C0, {0xAF, 0x41, 0x87, 0x47, 0x53, 0x8F, 0x10, 0xE5}};

// Only the leading methods we call; the order is the interface's.
struct IApplicationView : IInspectable {
  virtual HRESULT STDMETHODCALLTYPE SetFocus() = 0;
  virtual HRESULT STDMETHODCALLTYPE SwitchTo() = 0;
  virtual HRESULT STDMETHODCALLTYPE TryInvokeBack(void* callback) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetThumbnailWindow(HWND* hwnd) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetMonitor(void** monitor) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetVisibility(int* visibility) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetCloak(int cloakType, int flags) = 0;
};

struct IApplicationViewCollection : IUnknown {
  virtual HRESULT STDMETHODCALLTYPE GetViews(IObjectArray** array) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetViewsByZOrder(IObjectArray** array) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetViewsByAppUserModelId(PCWSTR id, IObjectArray** array) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetViewForHwnd(HWND hwnd, IApplicationView** view) = 0;
};

IApplicationViewCollection* gViews = nullptr;

IApplicationViewCollection* views(bool fresh) {
  if (fresh && gViews) {
    gViews->Release();
    gViews = nullptr;
  }
  if (gViews) return gViews;
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // already initialised by Qt: harmless
  IServiceProvider* provider = nullptr;
  if (FAILED(CoCreateInstance(kImmersiveShell, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&provider))) || !provider) return nullptr;
  provider->QueryService(kViewCollectionIid, kViewCollectionIid, reinterpret_cast<void**>(&gViews));
  provider->Release();
  return gViews;
}

bool isCloaked(HWND hwnd) {
  DWORD cloaked = 0;
  return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0;
}

} // namespace

static int gCloaking = 0;
bool cloaking() { return gCloaking > 0; }

bool setCloaked(HWND hwnd, bool cloaked) {
  if (!IsWindow(hwnd)) return false;
  struct Busy {
    Busy() { gCloaking++; }
    ~Busy() { gCloaking--; }
  } busy;
  for (int attempt = 0; attempt < 2; attempt++) {
    // A restarted Explorer leaves the cached interface disconnected: fetch it again once.
    IApplicationViewCollection* collection = views(attempt > 0);
    if (!collection) return false;
    IApplicationView* view = nullptr;
    const HRESULT hr = collection->GetViewForHwnd(hwnd, &view);
    if (hr == RPC_E_DISCONNECTED || hr == RPC_S_SERVER_UNAVAILABLE || hr == HRESULT_FROM_WIN32(RPC_S_SERVER_UNAVAILABLE)) continue;
    if (FAILED(hr) || !view) return false; // no view: tool windows and the like
    // Cloak type 1 (shell), flags 2 to cloak and 0 to uncloak, as komorebi calls it.
    view->SetCloak(1, cloaked ? 2 : 0);
    view->Release();
    return isCloaked(hwnd) == cloaked;
  }
  return false;
}

} // namespace winakase::wm
