#pragma once

// Global hotkeys through a low-level keyboard hook, so Super (Win) combos that
// Explorer owns (Win+1..0, Win+Tab, ...) can be taken over the way Omarchy binds them.

#include <QHash>
#include <QSet>
#include <QObject>
#include <QString>

#include <functional>

#include <windows.h>

namespace winakase::wm {

enum Mod : quint8 { Super = 1, Shift = 2, Ctrl = 4, Alt = 8 };

struct Binding {
  QString chord; // as shown: "SUPER + SHIFT + 3"
  QString description;
  std::function<void()> action;
  bool once = false; // not again while the key is held
};

class Hotkeys : public QObject {
  Q_OBJECT

public:
  explicit Hotkeys(QObject* parent = nullptr);
  ~Hotkeys() override;

  static Hotkeys* instance();

  // `chord` uses Omarchy's notation: "SUPER + SHIFT + 3", "SUPER + TAB", "SUPER + code:10".
  bool bind(const QString& chord, const QString& description, std::function<void()> action);
  // The same, once per press however long the key is held.
  bool bindOnce(const QString& chord, const QString& description, std::function<void()> action);
  // Presses Ctrl (+ Shift) + key in the focused window, also with Super held down.
  void sendCtrl(DWORD vk, bool shift);
  // Super + C / V: a terminal's copy and paste have Shift too.
  void editKey(DWORD vk, bool terminalShift);
  void paste() { editKey('V', true); }
  void type(const QString& text);
  void voiceTyping(); // Win + H
  void tap(const QList<DWORD>& keys); // a shortcut of another app, as if pressed
  // Omarchy's hl.unbind, and all of them before they are read again.
  void unbind(const QString& chord);
  void clear();
  // While set, every key but the modifiers goes to it instead of to the windows: the one
  // that chooses a part of the screen, which leaves the focus where it is.
  void setGrab(std::function<void(DWORD vk, quint8 mods)> grab) { mGrab = std::move(grab); }
  bool start();
  // What is bound, in binding order, as Omarchy's keybindings list shows it:
  // "<chord> → <description>\twinakase\t<chord>" (selecting one runs it).
  QStringList records() const;
  bool run(const QString& chord) const;

  // Called from the hook; returns true to swallow the key.
  bool onKey(DWORD vk, bool down, bool injected);

  // Super + mouse (Omarchy's "SUPER + mouse:272/273"): drag and resize windows.
  // `begin` runs inside the hook and must be quick: true takes the press over.
  struct MouseDrag {
    std::function<bool(bool resize, POINT at)> begin;
    std::function<void(POINT at)> move; // coalesced, outside the hook
    std::function<void(POINT at)> end;
  };
  void setMouseDrag(MouseDrag drag) { mDrag = std::move(drag); }
  // Every pointer move outside a drag (coalesced, outside the hook): focus follows mouse.
  void setHover(std::function<void(POINT at)> hover) { mHover = std::move(hover); }
  bool onMouse(WPARAM message, const MSLLHOOKSTRUCT& info);

private:
  static quint32 key(quint8 mods, DWORD vk) { return (quint32(mods) << 16) | vk; }
  quint8 currentMods() const;

  HHOOK mHook = nullptr;
  HHOOK mMouseHook = nullptr;
  MouseDrag mDrag;
  int mDragButton = 0; // WM_LBUTTONUP / WM_RBUTTONUP of the drag under way, else 0
  POINT mDragPoint{};
  bool mMovePending = false;
  std::function<void(POINT)> mHover;
  POINT mHoverPoint{};
  bool mHoverPending = false;
  QHash<quint32, Binding> mBindings;
  QList<quint32> mOrder;
  void superUsed();
  std::function<void(DWORD, quint8)> mGrab;
  QSet<DWORD> mGrabbed; // pressed under a grab: their release is ours too
  DWORD mSuperHeld = 0; // the Win key held down on the keyboard, else 0
  DWORD mOnceHeld = 0;  // the key of a bindOnce chord, until it is let go
  bool mSuperUsed = false; // a Super chord fired while Super was held
  bool mAltUsed = false;   // an Alt chord (Alt+Tab) fired while Alt was held
};

} // namespace winakase::wm
