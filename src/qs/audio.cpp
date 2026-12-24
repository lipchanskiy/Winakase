#include "audio.h"

#include <QFileInfo>
#include <QMetaObject>

#include <windows.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <propsys.h>
#include <initguid.h> // so the property key below is defined here
#include <functiondiscoverykeys_devpkey.h>

namespace winakase::qs {
namespace {

Pipewire* gPipewire = nullptr;

template <typename T>
void release(T*& p) {
  if (p) p->Release();
  p = nullptr;
}

// Setting the default device: Windows' own Sound settings use this (undocumented)
// interface; there is no public one.
const CLSID kPolicyConfigClient = {0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}};
const IID kPolicyConfig = {0xf8679f50, 0x850a, 0x41cf, {0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8}};
struct IPolicyConfig : IUnknown {
  virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, void**) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, void**) = 0;
  virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, void*, void*) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
  virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR id, ERole role) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};

// Device arrivals, removals and default changes, on Windows' thread.
class Client : public IMMNotificationClient {
public:
  ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&mRef); }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG r = InterlockedDecrement(&mRef);
    if (!r) delete this;
    return r;
  }
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
    if (iid == __uuidof(IUnknown) || iid == __uuidof(IMMNotificationClient)) {
      *out = static_cast<IMMNotificationClient*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return changed(); }
  HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return changed(); }
  HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return changed(); }
  HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole role, LPCWSTR) override {
    return role == eConsole ? changed() : S_OK;
  }
  HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
  HRESULT changed() {
    if (gPipewire) QMetaObject::invokeMethod(gPipewire, "devicesChanged", Qt::QueuedConnection);
    return S_OK;
  }
  LONG mRef = 1;
};

// A device's volume changed (keys, another app): re-read it on our thread.
class VolumeCallback : public IAudioEndpointVolumeCallback {
public:
  explicit VolumeCallback(PwNodeAudio* audio) : mAudio(audio) {}
  ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&mRef); }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG r = InterlockedDecrement(&mRef);
    if (!r) delete this;
    return r;
  }
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
    if (iid == __uuidof(IUnknown) || iid == __uuidof(IAudioEndpointVolumeCallback)) {
      *out = static_cast<IAudioEndpointVolumeCallback*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA) override {
    QPointer<PwNodeAudio> audio = mAudio;
    if (audio) QMetaObject::invokeMethod(audio, [audio] { if (audio) audio->reread(); }, Qt::QueuedConnection);
    return S_OK;
  }
  QPointer<PwNodeAudio> mAudio;

private:
  LONG mRef = 1;
};

QString friendlyName(IMMDevice* device) {
  IPropertyStore* store = nullptr;
  QString name;
  if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &store))) {
    PROPVARIANT value;
    PropVariantInit(&value);
    if (SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR) name = QString::fromWCharArray(value.pwszVal);
    PropVariantClear(&value);
    store->Release();
  }
  return name;
}

QString deviceId(IMMDevice* device) {
  LPWSTR id = nullptr;
  QString result;
  if (SUCCEEDED(device->GetId(&id))) {
    result = QString::fromWCharArray(id);
    CoTaskMemFree(id);
  }
  return result;
}

QString processName(DWORD pid, QString* path = nullptr) {
  HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process) return {};
  wchar_t buffer[MAX_PATH];
  DWORD size = MAX_PATH;
  QString result;
  if (QueryFullProcessImageNameW(process, 0, buffer, &size)) {
    const QString full = QString::fromWCharArray(buffer, int(size));
    if (path) *path = full;
    result = QFileInfo(full).completeBaseName();
  }
  CloseHandle(process);
  return result;
}

QString describe(const QString& path) {
  const std::wstring file = path.toStdWString();
  DWORD ignored = 0;
  const DWORD size = GetFileVersionInfoSizeW(file.c_str(), &ignored);
  if (!size) return {};
  QByteArray data(int(size), Qt::Uninitialized);
  if (!GetFileVersionInfoW(file.c_str(), 0, size, data.data())) return {};
  struct Translation { WORD language, codePage; }* translations = nullptr;
  UINT length = 0;
  if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translations), &length) || length < sizeof(Translation)) return {};
  const std::wstring key = QStringLiteral("\\StringFileInfo\\%1%2\\FileDescription")
                               .arg(translations[0].language, 4, 16, QLatin1Char('0')).arg(translations[0].codePage, 4, 16, QLatin1Char('0')).toStdWString();
  wchar_t* value = nullptr;
  if (!VerQueryValueW(data.data(), key.c_str(), reinterpret_cast<void**>(&value), &length) || !length) return {};
  return QString::fromWCharArray(value).trimmed();
}

} // namespace

// ---------------------------------------------------------------- audio

PwNodeAudio::PwNodeAudio(IAudioEndpointVolume* endpoint, ISimpleAudioVolume* session, QObject* parent)
    : QObject(parent), mEndpoint(endpoint), mSession(session) {
  if (mEndpoint) {
    auto* callback = new VolumeCallback(this);
    if (SUCCEEDED(mEndpoint->RegisterControlChangeNotify(callback))) mCallback = callback;
    else callback->Release();
  }
  reread();
}

PwNodeAudio::~PwNodeAudio() {
  if (mEndpoint && mCallback) {
    auto* callback = static_cast<VolumeCallback*>(mCallback);
    callback->mAudio = nullptr;
    mEndpoint->UnregisterControlChangeNotify(callback);
    callback->Release();
  }
  release(mEndpoint);
  release(mSession);
}

void PwNodeAudio::reread() {
  float volume = 0;
  BOOL muted = FALSE;
  if (mEndpoint) {
    mEndpoint->GetMasterVolumeLevelScalar(&volume);
    mEndpoint->GetMute(&muted);
  } else if (mSession) {
    mSession->GetMasterVolume(&volume);
    mSession->GetMute(&muted);
  }
  if (!qFuzzyCompare(1.0 + volume, 1.0 + mVolume)) {
    mVolume = volume;
    emit volumesChanged();
  }
  if (bool(muted) != mMuted) {
    mMuted = muted;
    emit mutedChanged();
  }
}

void PwNodeAudio::setVolume(qreal volume) {
  const float v = float(qBound(0.0, volume, 1.0));
  if (mEndpoint) mEndpoint->SetMasterVolumeLevelScalar(v, nullptr);
  else if (mSession) mSession->SetMasterVolume(v, nullptr);
  reread();
}

void PwNodeAudio::setMuted(bool muted) {
  if (mEndpoint) mEndpoint->SetMute(muted, nullptr);
  else if (mSession) mSession->SetMute(muted, nullptr);
  reread();
}

PwNode::~PwNode() { release(meter); }

// ---------------------------------------------------------------- pipewire

Pipewire::Pipewire(QObject* parent) : QObject(parent) {
  gPipewire = this;
  // App sessions come and go without a notification we hold on to: looked at
  // every two seconds, which is a handful of COM calls.
  mSessionTimer.setInterval(2000);
  connect(&mSessionTimer, &QTimer::timeout, this, &Pipewire::refreshSessions);
}

Pipewire::~Pipewire() {
  auto* enumerator = static_cast<IMMDeviceEnumerator*>(mEnumerator);
  if (enumerator && mClient) enumerator->UnregisterEndpointNotificationCallback(static_cast<IMMNotificationClient*>(mClient));
  if (mClient) static_cast<IMMNotificationClient*>(mClient)->Release();
  qDeleteAll(mStreams);
  qDeleteAll(mDevices);
  if (enumerator) enumerator->Release();
  gPipewire = nullptr;
}

Pipewire* Pipewire::instance() { return gPipewire; }

void Pipewire::start() {
  IMMDeviceEnumerator* enumerator = nullptr;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) {
    qWarning("audio: Core Audio is not available");
    return;
  }
  mEnumerator = enumerator;
  auto* client = new Client;
  if (SUCCEEDED(enumerator->RegisterEndpointNotificationCallback(client))) mClient = client;
  else client->Release();
  rebuildDevices();
  refreshSessions();
  mSessionTimer.start();
  mReady = true;
  emit readyChanged();
}

void Pipewire::devicesChanged() {
  rebuildDevices();
  refreshSessions();
}

void Pipewire::endpointChanged(const QString&) {}

void Pipewire::rebuildDevices() {
  auto* enumerator = static_cast<IMMDeviceEnumerator*>(mEnumerator);
  if (!enumerator) return;
  QList<PwNode*> kept;
  QHash<QString, PwNode*> old;
  for (auto* n : std::as_const(mDevices)) old.insert(n->endpointId, n);

  for (EDataFlow flow : {eRender, eCapture}) {
    IMMDeviceCollection* devices = nullptr;
    if (FAILED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &devices))) continue;
    UINT count = 0;
    devices->GetCount(&count);
    for (UINT i = 0; i < count; i++) {
      IMMDevice* device = nullptr;
      if (FAILED(devices->Item(i, &device))) continue;
      const QString id = deviceId(device);
      if (PwNode* existing = old.take(id)) {
        kept << existing;
        device->Release();
        continue;
      }
      auto* node = new PwNode(this);
      node->id = mNextId++;
      node->endpointId = id;
      node->isSink = flow == eRender;
      // ALSA-style names: Omarchy treats those as hardware, its own volume target.
      node->name = QStringLiteral("%1.win-%2").arg(node->isSink ? QStringLiteral("alsa_output") : QStringLiteral("alsa_input")).arg(qHash(id), 0, 16);
      node->description = friendlyName(device);
      node->type = node->isSink ? QStringLiteral("Audio/Sink") : QStringLiteral("Audio/Source");
      node->properties = {{QStringLiteral("node.description"), node->description},
                          {QStringLiteral("node.name"), node->name},
                          {QStringLiteral("media.class"), node->type}};
      IAudioEndpointVolume* volume = nullptr;
      device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&volume));
      device->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&node->meter));
      node->audio = new PwNodeAudio(volume, nullptr, node);
      device->Release();
      kept << node;
    }
    devices->Release();
  }
  for (auto* gone : std::as_const(old)) gone->deleteLater();
  mDevices = kept;

  auto defaultOf = [&](EDataFlow flow) -> PwNode* {
    IMMDevice* device = nullptr;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(flow, eConsole, &device))) return nullptr;
    const QString id = deviceId(device);
    device->Release();
    for (auto* n : std::as_const(mDevices)) if (n->endpointId == id) return n;
    return nullptr;
  };
  PwNode* sink = defaultOf(eRender);
  PwNode* source = defaultOf(eCapture);
  publish();
  if (sink != mDefaultSink) {
    mDefaultSink = sink;
    emit defaultAudioSinkChanged();
  }
  if (source != mDefaultSource) {
    mDefaultSource = source;
    emit defaultAudioSourceChanged();
  }
}

// The default output's app sessions, one stream per process.
void Pipewire::refreshSessions() {
  auto* enumerator = static_cast<IMMDeviceEnumerator*>(mEnumerator);
  if (!enumerator) return;
  QHash<QString, PwNode*> old;
  for (auto* n : std::as_const(mStreams)) old.insert(n->endpointId, n);
  QList<PwNode*> kept;

  IMMDevice* device = nullptr;
  IAudioSessionManager2* manager = nullptr;
  IAudioSessionEnumerator* sessions = nullptr;
  if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)) &&
      SUCCEEDED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&manager))) &&
      SUCCEEDED(manager->GetSessionEnumerator(&sessions))) {
    int count = 0;
    sessions->GetCount(&count);
    for (int i = 0; i < count; i++) {
      IAudioSessionControl* control = nullptr;
      IAudioSessionControl2* control2 = nullptr;
      if (FAILED(sessions->GetSession(i, &control))) continue;
      control->QueryInterface(IID_PPV_ARGS(&control2));
      control->Release();
      if (!control2) continue;
      DWORD pid = 0;
      AudioSessionState state = AudioSessionStateExpired;
      control2->GetProcessId(&pid);
      control2->GetState(&state);
      // System sounds and gone sessions are not apps.
      if (!pid || control2->IsSystemSoundsSession() == S_OK || state == AudioSessionStateExpired) {
        control2->Release();
        continue;
      }
      const QString key = QString::number(pid);
      if (PwNode* existing = old.take(key)) {
        static_cast<PwNodeAudio*>(existing->audio)->reread();
        kept << existing;
        control2->Release();
        continue;
      }
      bool duplicate = false;
      for (auto* n : std::as_const(kept)) duplicate |= n->endpointId == key;
      if (duplicate) {
        control2->Release();
        continue;
      }
      QString path;
      const QString exe = processName(pid, &path);
      const QString name = describe(path).isEmpty() ? exe : describe(path);
      auto* node = new PwNode(this);
      node->id = mNextId++;
      node->endpointId = key;
      node->isSink = true;
      node->isStream = true;
      node->name = QStringLiteral("win-stream.%1").arg(exe.toLower());
      node->description = name;
      node->type = QStringLiteral("Stream/Output/Audio");
      node->properties = {{QStringLiteral("application.name"), name},
                          {QStringLiteral("application.process.binary"), exe},
                          {QStringLiteral("application.process.id"), int(pid)},
                          {QStringLiteral("media.class"), node->type}};
      ISimpleAudioVolume* volume = nullptr;
      control2->QueryInterface(IID_PPV_ARGS(&volume));
      control2->QueryInterface(IID_PPV_ARGS(&node->meter));
      node->audio = new PwNodeAudio(nullptr, volume, node);
      control2->Release();
      kept << node;
    }
  }
  release(sessions);
  release(manager);
  release(device);
  const bool changed = !old.isEmpty() || kept.size() != mStreams.size();
  for (auto* gone : std::as_const(old)) gone->deleteLater();
  mStreams = kept;
  if (changed) publish();
}

void Pipewire::publish() {
  QList<QObject*> values;
  for (auto* n : std::as_const(mDevices)) values << n;
  for (auto* n : std::as_const(mStreams)) values << n;
  mNodes.setValues(values);
}

PwNode* Pipewire::nextSink() const {
  QList<PwNode*> sinks;
  for (auto* n : mDevices)
    if (n->isSink) sinks << n;
  return sinks.isEmpty() ? nullptr : sinks[(sinks.indexOf(mDefaultSink.data()) + 1) % sinks.size()];
}

void Pipewire::setDefault(QObject* object, bool sink) {
  auto* node = qobject_cast<PwNode*>(object);
  if (!node || node->isStream || node->isSink != sink) return;
  IPolicyConfig* policy = nullptr;
  if (FAILED(CoCreateInstance(kPolicyConfigClient, nullptr, CLSCTX_ALL, kPolicyConfig, reinterpret_cast<void**>(&policy))) || !policy) {
    qWarning("audio: cannot set the default device");
    return;
  }
  const std::wstring id = node->endpointId.toStdWString();
  for (ERole role : {eConsole, eMultimedia, eCommunications}) policy->SetDefaultEndpoint(id.c_str(), role);
  policy->Release();
  // The notification client reports the change; take it now as well.
  rebuildDevices();
}

// ---------------------------------------------------------------- peaks

PwNodePeakMonitor::PwNodePeakMonitor(QObject* parent) : QObject(parent) {
  mTimer.setInterval(50); // a meter: only while shown
  connect(&mTimer, &QTimer::timeout, this, &PwNodePeakMonitor::update);
}

void PwNodePeakMonitor::setNode(QObject* node) {
  mNode = qobject_cast<PwNode*>(node);
  emit nodeChanged();
  if (mEnabled && mNode && mNode->meter) mTimer.start(); else mTimer.stop();
}

void PwNodePeakMonitor::setEnabled(bool enabled) {
  if (enabled == mEnabled) return;
  mEnabled = enabled;
  emit enabledChanged();
  if (mEnabled && mNode && mNode->meter) mTimer.start(); else mTimer.stop();
  if (!mEnabled && mPeak != 0) {
    mPeak = 0;
    emit peaksChanged();
  }
}

void PwNodePeakMonitor::update() {
  float peak = 0;
  if (mNode && mNode->meter) mNode->meter->GetPeakValue(&peak);
  if (!qFuzzyCompare(1.0 + peak, 1.0 + mPeak)) {
    mPeak = peak;
    emit peaksChanged();
  }
}

} // namespace winakase::qs
