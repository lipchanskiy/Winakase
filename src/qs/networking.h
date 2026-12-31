#pragma once

// Quickshell.Networking on Windows: the Wi-Fi interface and its networks from the
// Native WiFi API, a wired adapter from the adapter list, connectivity from the
// Network List Manager. Changes come from Windows' notifications.

#include "hyprland.h" // ObjectList

#include <QObject>
#include <QTimer>

namespace winakase::qs {

class WifiNetwork : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString name MEMBER name NOTIFY changed)
  Q_PROPERTY(qreal signalStrength MEMBER signalStrength NOTIFY changed)
  Q_PROPERTY(bool connected MEMBER connected NOTIFY changed)
  Q_PROPERTY(bool known MEMBER known NOTIFY changed)
  Q_PROPERTY(int security MEMBER security NOTIFY changed)
  Q_PROPERTY(bool stateChanging READ no NOTIFY changed)
  Q_PROPERTY(bool hidden READ no CONSTANT)
public:
  using QObject::QObject;
  bool no() const { return false; }
  Q_INVOKABLE void connect();
  Q_INVOKABLE void disconnect();
  Q_INVOKABLE void forget();
  QString name, profile, interfaceName;
  qreal signalStrength = 0;
  bool connected = false, known = false;
  int security = 0;
signals:
  void changed();
  void connectionFailed(int reason); // never: the command that connects says why
};

class NetworkDevice : public QObject {
  Q_OBJECT
  Q_PROPERTY(int type MEMBER type CONSTANT)
  Q_PROPERTY(QString name MEMBER name NOTIFY changed)
  Q_PROPERTY(bool connected MEMBER connected NOTIFY changed)
  Q_PROPERTY(QObject* networks READ networks CONSTANT)
  Q_PROPERTY(bool scannerEnabled READ scannerEnabled WRITE setScannerEnabled NOTIFY scannerEnabledChanged)
public:
  using QObject::QObject;
  QObject* networks() { return &list; }
  bool scannerEnabled() const { return scanning; }
  void setScannerEnabled(bool enabled);
  int type = 0; // DeviceType: 1 wired, 2 wifi
  QString name, guid;
  bool connected = false;
  bool scanning = false;
  ObjectList list;
  QList<WifiNetwork*> items;
signals:
  void changed();
  void scannerEnabledChanged();
};

class Networking : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool wifiEnabled READ wifiEnabled WRITE setWifiEnabled NOTIFY changed)
  Q_PROPERTY(bool wifiHardwareEnabled READ wifiHardwareEnabled NOTIFY changed)
  Q_PROPERTY(int connectivity READ connectivity NOTIFY connectivityChanged)
  Q_PROPERTY(bool connectivityCheckEnabled READ yes CONSTANT)
  Q_PROPERTY(bool canCheckConnectivity READ yes CONSTANT)
  Q_PROPERTY(int backend READ backend CONSTANT)
  Q_PROPERTY(QObject* devices READ devices CONSTANT)
public:
  explicit Networking(QObject* parent = nullptr);
  ~Networking() override;
  void start();
  bool yes() const { return true; }
  int backend() const { return 1; } // NetworkManager: what the panel expects
  bool wifiEnabled() const { return mWifiEnabled; }
  void setWifiEnabled(bool enabled);
  bool wifiHardwareEnabled() const { return mWifiHardware; }
  int connectivity() const { return mConnectivity; }
  QObject* devices() { return &mDevices; }
  Q_INVOKABLE void checkConnectivity();
  Q_INVOKABLE void changedOutside(); // from Windows' threads, queued
  void scan(NetworkDevice* device);
  void* wlan() const { return mWlan; }

signals:
  void changed();
  void connectivityChanged();

private:
  struct Found;
  void refresh();
  static void readWifi(void* wlan, Found& found); // on a thread of its own, as the next
  static int readConnectivity();
  void readWired();
  void take(const Found& found);
  void takeWifi(NetworkDevice* device, const Found& found);
  void showDevices();

  void* mWlan = nullptr;
  void* mIpNotify = nullptr;
  ObjectList mDevices;
  NetworkDevice* mWifi = nullptr;
  NetworkDevice* mWired = nullptr;
  bool mWifiEnabled = false, mWifiHardware = false;
  int mConnectivity = 0;
  bool mReading = false, mReadAgain = false;
  QTimer mDebounce, mScanTimer;
};

} // namespace winakase::qs
