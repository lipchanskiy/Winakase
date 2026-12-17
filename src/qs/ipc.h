#pragma once

#include <QObject>
#include <QString>

namespace winakase::qs {

// Quickshell's IpcHandler: an object whose functions answer `qs ipc call <target> <function>`.
// Omarchy's keybindings reach the shell this way ({ ipc = "notifications.act" }); here the
// hotkeys call the function in-process.
class IpcHandler : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString target READ target WRITE setTarget NOTIFY targetChanged)
  Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)

 public:
  explicit IpcHandler(QObject* parent = nullptr);
  ~IpcHandler() override;

  QString target() const { return mTarget; }
  void setTarget(const QString& target);
  bool enabled() const { return mEnabled; }
  void setEnabled(bool enabled);

  // Calls `function` without arguments on the enabled handler for `target`. False if there
  // is none, or it has no such function.
  static bool call(const QString& target, const QString& function);

 signals:
  void targetChanged();
  void enabledChanged();

 private:
  QString mTarget;
  bool mEnabled = true;
};

} // namespace winakase::qs
