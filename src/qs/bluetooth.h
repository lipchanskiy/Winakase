#pragma once

// Quickshell.Bluetooth on Windows: the radio, the paired devices as they come and go, and
// others nearby while the panel scans. Pairing that needs a code is Windows' own page to do.

#include "hyprland.h" // ObjectList

#include <QHash>
#include <QTimer>
#include <QObject>

#include <functional>
#include <memory>

namespace winakase::qs {

class Bluetooth;

class BluetoothDevice : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString address MEMBER address CONSTANT)
  Q_PROPERTY(QString name MEMBER name NOTIFY nameChanged)
  Q_PROPERTY(QString deviceName MEMBER name NOTIFY nameChanged)
  Q_PROPERTY(QString icon READ none CONSTANT)
  Q_PROPERTY(bool connected READ connected NOTIFY connectedChanged)
  Q_PROPERTY(int state MEMBER state NOTIFY stateChanged) // BluetoothDeviceState
  Q_PROPERTY(bool paired READ paired NOTIFY pairedChanged)
  Q_PROPERTY(bool bonded READ paired NOTIFY pairedChanged)
  Q_PROPERTY(bool trusted READ paired NOTIFY pairedChanged)
  Q_PROPERTY(bool blocked READ no CONSTANT)
  Q_PROPERTY(bool pairing MEMBER pairing NOTIFY pairingChanged)
  Q_PROPERTY(bool batteryAvailable READ hasBattery NOTIFY batteryChanged)
  Q_PROPERTY(qreal battery READ battery NOTIFY batteryChanged) // 0..1
public:
  using QObject::QObject;
  QString none() const { return {}; }
  bool no() const { return false; }
  bool connected() const { return state == 1; }
  bool paired() const { return isPaired; }
  bool hasBattery() const { return percent >= 0; }
  qreal battery() const { return qMax(0, percent) / 100.0; }
  Q_INVOKABLE void connect();
  Q_INVOKABLE void disconnect();
  Q_INVOKABLE void pair();
  Q_INVOKABLE void cancelPair() {}
  Q_INVOKABLE void forget();

  QString address, name;
  int state = 0; // disconnected, connected, disconnecting, connecting
  bool isPaired = false, pairing = false;
  int percent = -1;
  // Windows' ids for it: a device can be there twice, as classic and as low energy.
  struct Side {
    QString id, name, container;
    bool connected = false, paired = false;
  };
  QHash<QString, Side> sides;
signals:
  void nameChanged();
  void connectedChanged();
  void stateChanged();
  void pairedChanged();
  void pairingChanged();
  void batteryChanged();
};

class BluetoothAdapter : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString name READ name CONSTANT)
  Q_PROPERTY(QString adapterId READ name CONSTANT)
  Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
  Q_PROPERTY(int state READ state NOTIFY enabledChanged)
  Q_PROPERTY(bool discovering READ discovering WRITE setDiscovering NOTIFY discoveringChanged)
  Q_PROPERTY(bool discoverable READ no CONSTANT)
  Q_PROPERTY(bool pairable READ yes CONSTANT)
  Q_PROPERTY(QObject* devices READ devices CONSTANT)
public:
  explicit BluetoothAdapter(Bluetooth* owner);
  QString name() const { return QStringLiteral("hci0"); }
  bool yes() const { return true; }
  bool no() const { return false; }
  bool enabled() const { return on; }
  void setEnabled(bool enabled);
  int state() const { return on ? 1 : 0; }
  bool discovering() const { return scanning; }
  void setDiscovering(bool scan);
  QObject* devices();
  bool on = false, scanning = false;
signals:
  void enabledChanged();
  void discoveringChanged();
private:
  Bluetooth* mOwner;
};

class Bluetooth : public QObject {
  Q_OBJECT
  Q_PROPERTY(QObject* defaultAdapter READ defaultAdapter NOTIFY defaultAdapterChanged)
  Q_PROPERTY(QObject* adapters READ adapters CONSTANT)
  Q_PROPERTY(QObject* devices READ devices CONSTANT)
public:
  explicit Bluetooth(QObject* parent = nullptr);
  ~Bluetooth() override;
  static Bluetooth* instance();
  void start();
  QObject* defaultAdapter() { return mPresent ? &mAdapter : nullptr; }
  QObject* adapters() { return &mAdapters; }
  QObject* devices() { return &mDevices; }
  const QList<BluetoothDevice*>& list() const { return mItems; }
  BluetoothDevice* find(const QString& addressOrName) const;

  void setPower(bool on);
  void scan(bool on);
  void connectDevice(BluetoothDevice* device);
  void disconnectDevice(BluetoothDevice* device);
  void pairDevice(BluetoothDevice* device);
  void forgetDevice(BluetoothDevice* device);

  struct Windows;
signals:
  void defaultAdapterChanged();
private:
  void radio(bool present, bool on);
  void seen(const QString& address, const QString& kind, const BluetoothDevice::Side& side);
  void gone(const QString& id, bool scanEnded);
  void settle(BluetoothDevice* device);
  void readBatteries();
  // `work` on a thread of its own with the device marked as being in `state`; then as it is.
  void act(BluetoothDevice* device, int state, std::function<bool()> work);

  std::unique_ptr<Windows> mWindows;
  BluetoothAdapter mAdapter{this};
  ObjectList mAdapters, mDevices;
  QList<BluetoothDevice*> mItems;
  QTimer mBatteryTimer;
  bool mPresent = false;
};

void registerBluetooth(Bluetooth* bluetooth);

} // namespace winakase::qs
