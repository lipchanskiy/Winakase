#pragma once

// Quickshell.Services.UPower on Windows: the battery from its driver, the power mode
// (Settings > System > Power) as Omarchy's three profiles. Windows keeps one mode for the
// charger and one for the battery and switches between them itself.

#include "hyprland.h" // ObjectList

#include <QObject>
#include <QStringList>
#include <QTimer>

namespace winakase::qs {

class UPowerDevice : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool ready READ yes CONSTANT)
  Q_PROPERTY(bool powerSupply READ yes CONSTANT)
  Q_PROPERTY(bool isPresent MEMBER isPresent NOTIFY isPresentChanged)
  Q_PROPERTY(bool isLaptopBattery MEMBER isPresent NOTIFY isPresentChanged)
  Q_PROPERTY(qreal percentage MEMBER percentage NOTIFY percentageChanged) // 0..1
  Q_PROPERTY(int state MEMBER state NOTIFY stateChanged)
  Q_PROPERTY(qreal timeToEmpty MEMBER timeToEmpty NOTIFY timeToEmptyChanged) // s
  Q_PROPERTY(qreal timeToFull MEMBER timeToFull NOTIFY timeToFullChanged)
  Q_PROPERTY(qreal energy MEMBER energy NOTIFY energyChanged) // Wh
  Q_PROPERTY(qreal energyCapacity MEMBER energyCapacity NOTIFY energyCapacityChanged)
  Q_PROPERTY(qreal changeRate MEMBER changeRate NOTIFY changeRateChanged) // W
  Q_PROPERTY(qreal healthPercentage MEMBER healthPercentage NOTIFY healthChanged)
  Q_PROPERTY(bool healthSupported READ healthSupported NOTIFY healthChanged)
  Q_PROPERTY(int type READ type CONSTANT)
  Q_PROPERTY(QString iconName READ none CONSTANT)
  Q_PROPERTY(QString model READ none CONSTANT)
  Q_PROPERTY(QString nativePath READ none CONSTANT)
public:
  using QObject::QObject;
  bool yes() const { return true; }
  int type() const { return 2; } // UPowerDeviceType.Battery
  QString none() const { return {}; }
  bool healthSupported() const { return healthPercentage > 0; }
  bool isPresent = false;
  int state = 0;
  qreal percentage = 0, timeToEmpty = 0, timeToFull = 0, energy = 0, energyCapacity = 0, changeRate = 0, healthPercentage = 0;
signals:
  void isPresentChanged();
  void percentageChanged();
  void stateChanged();
  void timeToEmptyChanged();
  void timeToFullChanged();
  void energyChanged();
  void energyCapacityChanged();
  void changeRateChanged();
  void healthChanged();
};

class UPower : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool onBattery READ onBattery NOTIFY onBatteryChanged)
  Q_PROPERTY(QObject* displayDevice READ displayDevice CONSTANT)
  Q_PROPERTY(QObject* devices READ devices CONSTANT)
public:
  using QObject::QObject;
  ~UPower() override;
  void start();
  bool onBattery() const { return mOnBattery; }
  QObject* displayDevice() { return &mDevice; }
  QObject* devices() { return &mDevices; }
  Q_INVOKABLE void refresh();
signals:
  void onBatteryChanged();
private:
  bool mOnBattery = false;
  UPowerDevice mDevice;
  ObjectList mDevices;
  QTimer mTimer;
  QList<void*> mNotify;
};

class PowerProfiles : public QObject {
  Q_OBJECT
  Q_PROPERTY(int profile READ profile WRITE setProfile NOTIFY profileChanged)
  Q_PROPERTY(bool hasPerformanceProfile READ supported CONSTANT)
  Q_PROPERTY(int degradationReason READ zero CONSTANT)
  Q_PROPERTY(QVariantList holds READ holds CONSTANT)
public:
  explicit PowerProfiles(QObject* parent = nullptr);
  ~PowerProfiles() override;
  static PowerProfiles* instance();
  void start();
  int zero() const { return 0; }
  QVariantList holds() const { return {}; }
  int profile() const { return mProfile < 0 ? 1 : mProfile; } // PowerProfile
  bool supported() const { return mProfile >= 0; }
  void setProfile(int profile);
  // For the charger or the battery; the one in use when `source` is neither.
  bool set(int profile, const QString& source);
  Q_INVOKABLE void refresh();
  static QStringList names(); // by PowerProfile's numbers
signals:
  void profileChanged();
private:
  int mProfile = -1; // Windows has no power mode here
  void* mNotify = nullptr;
};

void registerPower(UPower* power, PowerProfiles* profiles);

} // namespace winakase::qs
