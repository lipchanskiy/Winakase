#pragma once

// Quickshell.Services.Pipewire on Windows, over Core Audio: endpoints are the nodes
// (render ones sinks, capture ones sources), per-app sessions of the default output
// are playback streams. Omarchy's audio panel, bar icon, media and voice plugins read
// these as they read PipeWire's.

#include "hyprland.h" // ObjectList

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantMap>

struct IAudioEndpointVolume;
struct ISimpleAudioVolume;
struct IAudioMeterInformation;

namespace winakase::qs {

class PwNodeAudio : public QObject {
  Q_OBJECT
  Q_PROPERTY(qreal volume READ volume WRITE setVolume NOTIFY volumesChanged)
  Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY mutedChanged)
  Q_PROPERTY(QList<qreal> volumes READ volumes NOTIFY volumesChanged)
  Q_PROPERTY(QVariantList channels READ channels CONSTANT)
public:
  PwNodeAudio(IAudioEndpointVolume* endpoint, ISimpleAudioVolume* session, QObject* parent);
  ~PwNodeAudio() override;
  qreal volume() const { return mVolume; }
  bool muted() const { return mMuted; }
  QList<qreal> volumes() const { return {mVolume, mVolume}; }
  QVariantList channels() const { return {1, 2}; }
  void setVolume(qreal volume);
  void setMuted(bool muted);
  void reread(); // from Windows: emits what changed

signals:
  void volumesChanged();
  void mutedChanged();

private:
  IAudioEndpointVolume* mEndpoint = nullptr;
  ISimpleAudioVolume* mSession = nullptr;
  void* mCallback = nullptr;
  qreal mVolume = 0;
  bool mMuted = false;
};

class PwNode : public QObject {
  Q_OBJECT
  Q_PROPERTY(int id MEMBER id CONSTANT)
  Q_PROPERTY(QString name MEMBER name CONSTANT)
  Q_PROPERTY(QString description MEMBER description NOTIFY changed)
  Q_PROPERTY(QString nickname MEMBER description NOTIFY changed)
  Q_PROPERTY(bool isSink MEMBER isSink CONSTANT)
  Q_PROPERTY(bool isStream MEMBER isStream CONSTANT)
  Q_PROPERTY(QString type MEMBER type CONSTANT)
  Q_PROPERTY(bool ready READ yes CONSTANT)
  Q_PROPERTY(QVariantMap properties MEMBER properties NOTIFY changed)
  Q_PROPERTY(QObject* audio MEMBER audio CONSTANT)
public:
  using QObject::QObject;
  ~PwNode() override;
  bool yes() const { return true; }
  int id = 0;
  QString name, description, type;
  bool isSink = false, isStream = false;
  QVariantMap properties;
  QObject* audio = nullptr; // PwNodeAudio
  QString endpointId;       // device id, or "<pid>" for a stream
  IAudioMeterInformation* meter = nullptr;
signals:
  void changed();
};

class Pipewire : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
  Q_PROPERTY(QObject* nodes READ nodes CONSTANT)
  Q_PROPERTY(QObject* links READ links CONSTANT)
  Q_PROPERTY(QObject* linkGroups READ linkGroups CONSTANT)
  Q_PROPERTY(QObject* defaultAudioSink READ defaultSink NOTIFY defaultAudioSinkChanged)
  Q_PROPERTY(QObject* defaultAudioSource READ defaultSource NOTIFY defaultAudioSourceChanged)
  Q_PROPERTY(QObject* preferredDefaultAudioSink READ defaultSink WRITE setDefaultSink NOTIFY defaultAudioSinkChanged)
  Q_PROPERTY(QObject* preferredDefaultAudioSource READ defaultSource WRITE setDefaultSource NOTIFY defaultAudioSourceChanged)
public:
  explicit Pipewire(QObject* parent = nullptr);
  static Pipewire* instance(); // null before the shell's QML asks for sound
  ~Pipewire() override;
  void start();
  bool ready() const { return mReady; }
  QObject* nodes() { return &mNodes; }
  QObject* links() { return &mLinks; }
  QObject* linkGroups() { return &mLinks; }
  QObject* defaultSink() const { return mDefaultSink; }
  QObject* defaultSource() const { return mDefaultSource; }
  void setDefaultSink(QObject* node) { setDefault(node, true); }
  void setDefaultSource(QObject* node) { setDefault(node, false); }
  PwNode* nextSink() const; // after the default one, around; null without any

  Q_INVOKABLE void devicesChanged();   // from Windows' notification thread, queued
  Q_INVOKABLE void endpointChanged(const QString& id);

signals:
  void readyChanged();
  void defaultAudioSinkChanged();
  void defaultAudioSourceChanged();

private:
  void setDefault(QObject* node, bool sink);
  void rebuildDevices();
  void refreshSessions();
  void publish();

  bool mReady = false;
  ObjectList mNodes, mLinks;
  QList<PwNode*> mDevices, mStreams;
  QPointer<PwNode> mDefaultSink, mDefaultSource;
  QTimer mSessionTimer;
  void* mEnumerator = nullptr; // IMMDeviceEnumerator
  void* mClient = nullptr;     // IMMNotificationClient
  int mNextId = 1;
};

class PwNodePeakMonitor : public QObject {
  Q_OBJECT
  Q_PROPERTY(QObject* node READ node WRITE setNode NOTIFY nodeChanged)
  Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
  Q_PROPERTY(qreal peak READ peak NOTIFY peaksChanged)
  Q_PROPERTY(QList<qreal> peaks READ peaks NOTIFY peaksChanged)
public:
  explicit PwNodePeakMonitor(QObject* parent = nullptr);
  QObject* node() const { return mNode; }
  void setNode(QObject* node);
  bool enabled() const { return mEnabled; }
  void setEnabled(bool enabled);
  qreal peak() const { return mPeak; }
  QList<qreal> peaks() const { return {mPeak, mPeak}; }
signals:
  void nodeChanged();
  void enabledChanged();
  void peaksChanged();
private:
  void update();
  QPointer<PwNode> mNode;
  bool mEnabled = true;
  qreal mPeak = 0;
  QTimer mTimer;
};

} // namespace winakase::qs
