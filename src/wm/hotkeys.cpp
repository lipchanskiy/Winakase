#include "hotkeys.h"

#include <QRegularExpression>

#include <QMetaObject>
#include <QStringList>
#include <QTimer>

namespace winakase::wm {
namespace {

Hotkeys* gInstance = nullptr;

// Injected by us; marks our own synthetic input so the hook lets it through.
constexpr ULONG_PTR kOwnInput = 0x574E4B53; // "WNKS"
// An unassigned virtual key: tapping it while Win is down stops the Start menu opening.
constexpr WORD kMaskKey = 0xE8;

LRESULT CALLBACK hookProc(int code, WPARAM wParam, LPARAM lParam) {
  if (code == HC_ACTION && gInstance) {
    const auto* info = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
    if (info->dwExtraInfo != kOwnInput) {
      const bool down = wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN;
      if (gInstance->onKey(info->vkCode, down, info->flags & LLKHF_INJECTED)) return 1;
    }
  }
  return CallNextHookEx(nullptr, code, wParam, lParam);
}

LRESULT CALLBACK mouseProc(int code, WPARAM wParam, LPARAM lParam) {
  if (code == HC_ACTION && gInstance) {
    const auto* info = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);
    if (gInstance->onMouse(wParam, *info)) return 1;
  }
  return CallNextHookEx(nullptr, code, wParam, lParam);
}

// The wheel has no virtual key; bindings name it like Hyprland does.
constexpr DWORD kWheelDown = 0x10001; // "mouse_down"
constexpr DWORD kWheelUp = 0x10002;   // "mouse_up"

void tapMaskKey() {
  INPUT inputs[2]{};
  for (auto& in : inputs) {
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = kMaskKey;
    in.ki.dwExtraInfo = kOwnInput;
  }
  inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
  SendInput(2, inputs, sizeof(INPUT));
}

DWORD parseKey(const QString& name) {
  const QString k = name.trimmed().toUpper();
  if (k.startsWith(QLatin1String("CODE:"))) {
    // X11 keycodes as used in Omarchy's bindings: 10..19 are the digit row 1..0, 49 is grave.
    const int code = k.mid(5).toInt();
    if (code >= 10 && code <= 18) return DWORD('1' + code - 10);
    if (code == 19) return DWORD('0');
    if (code == 49) return VK_OEM_3;
    if (code == 20) return VK_OEM_MINUS;
    if (code == 21) return VK_OEM_PLUS; // the = key
    if (code == 34) return VK_OEM_4;    // [
    if (code == 35) return VK_OEM_6;    // ]
    if (code == 201) return VK_F23;     // the Copilot key, with Super + Shift
    return 0;
  }
  if (k.size() == 1 && (k.at(0).isLetterOrNumber())) return DWORD(k.at(0).unicode());
  if (k == QLatin1String("MOUSE_DOWN")) return kWheelDown;
  if (k == QLatin1String("MOUSE_UP")) return kWheelUp;
  static const QHash<QString, DWORD> named{
      {QStringLiteral("TAB"), VK_TAB},     {QStringLiteral("RETURN"), VK_RETURN}, {QStringLiteral("SPACE"), VK_SPACE},
      {QStringLiteral("ESCAPE"), VK_ESCAPE}, {QStringLiteral("LEFT"), VK_LEFT},   {QStringLiteral("RIGHT"), VK_RIGHT},
      {QStringLiteral("UP"), VK_UP},       {QStringLiteral("DOWN"), VK_DOWN},     {QStringLiteral("COMMA"), VK_OEM_COMMA},
      {QStringLiteral("PERIOD"), VK_OEM_PERIOD}, {QStringLiteral("MINUS"), VK_OEM_MINUS}, {QStringLiteral("EQUAL"), VK_OEM_PLUS},
      {QStringLiteral("BACKSPACE"), VK_BACK}, {QStringLiteral("DELETE"), VK_DELETE}, {QStringLiteral("SLASH"), VK_OEM_2},
      {QStringLiteral("XF86AUDIORAISEVOLUME"), VK_VOLUME_UP}, {QStringLiteral("XF86AUDIOLOWERVOLUME"), VK_VOLUME_DOWN},
      {QStringLiteral("XF86AUDIOMUTE"), VK_VOLUME_MUTE},
      {QStringLiteral("PRINT"), VK_SNAPSHOT},
      {QStringLiteral("HOME"), VK_HOME},       {QStringLiteral("END"), VK_END},
  };
  if (auto it = named.constFind(k); it != named.cend()) return *it;
  if (k.size() >= 2 && k.at(0) == QLatin1Char('F')) {
    const int f = k.mid(1).toInt();
    if (f >= 1 && f <= 24) return DWORD(VK_F1 + f - 1);
  }
  return 0;
}

} // namespace

Hotkeys::Hotkeys(QObject* parent): QObject(parent) { gInstance = this; }

Hotkeys::~Hotkeys() {
  if (mHook) UnhookWindowsHookEx(mHook);
  if (mMouseHook) UnhookWindowsHookEx(mMouseHook);
  gInstance = nullptr;
}

Hotkeys* Hotkeys::instance() { return gInstance; }

// "SUPER + SHIFT + code:10" as modifiers and a virtual key, 0 for one unknown here.
static std::pair<quint8, DWORD> parseChord(const QString& chord) {
  quint8 mods = 0;
  DWORD vk = 0;
  for (const QString& part : chord.split(QLatin1Char('+'))) {
    const QString p = part.trimmed().toUpper();
    if (p == QLatin1String("SUPER")) mods |= Super;
    else if (p == QLatin1String("SHIFT")) mods |= Shift;
    else if (p == QLatin1String("CTRL") || p == QLatin1String("CONTROL")) mods |= Ctrl;
    else if (p == QLatin1String("ALT")) mods |= Alt;
    else vk = parseKey(p);
  }
  return {mods, vk};
}

bool Hotkeys::bind(const QString& chord, const QString& description, std::function<void()> action) {
  const auto [mods, vk] = parseChord(chord);
  if (!vk) {
    qInfo("hotkeys: skipping unsupported chord '%s' (%s)", qPrintable(chord), qPrintable(description));
    return false;
  }
  // Hyprland runs every binding of a chord (Omarchy binds ALT + TAB twice): in order.
  const auto k = key(mods, vk);
  if (auto it = mBindings.find(k); it != mBindings.end()) {
    auto first = it->action;
    it->action = [first, second = std::move(action)] {
      first();
      second();
    };
    it->description += QStringLiteral("; ") + description;
    return true;
  }
  // Omarchy's X11 key codes read as the keys they are.
  QString shown = chord;
  static const QRegularExpression code(QStringLiteral(R"(code:(\d+))"));
  if (const auto m = code.match(shown); m.hasMatch()) {
    static const QHash<int, QString> names{{19, QStringLiteral("0")}, {20, QStringLiteral("-")}, {21, QStringLiteral("=")}, {34, QStringLiteral("[")},
                                           {35, QStringLiteral("]")}, {49, QStringLiteral("`")}, {201, QStringLiteral("Copilot")}};
    const int c = m.captured(1).toInt();
    const QString name = c >= 10 && c <= 18 ? QString::number(c - 9) : names.value(c, m.captured(0));
    shown.replace(m.capturedStart(), m.capturedLength(), name);
  }
  mBindings.insert(k, Binding{shown, description, std::move(action)});
  mOrder << k;
  return true;
}

QStringList Hotkeys::records() const {
  int width = 0;
  for (quint32 k : mOrder) width = qMax(width, int(mBindings.value(k).chord.size()));
  QStringList out;
  for (quint32 k : mOrder) {
    const Binding& b = mBindings[k];
    out << b.chord.leftJustified(width) + QStringLiteral(" → ") + b.description + QStringLiteral("\twinakase\t") + b.chord;
  }
  return out;
}

bool Hotkeys::run(const QString& chord) const {
  for (quint32 k : mOrder) {
    const Binding& b = mBindings[k];
    if (b.chord != chord) continue;
    auto action = b.action;
    QMetaObject::invokeMethod(const_cast<Hotkeys*>(this), [action] { action(); }, Qt::QueuedConnection);
    return true;
  }
  return false;
}

bool Hotkeys::bindOnce(const QString& chord, const QString& description, std::function<void()> action) {
  if (!bind(chord, description, std::move(action))) return false;
  mBindings[mOrder.last()].once = true;
  return true;
}

void Hotkeys::unbind(const QString& chord) {
  const auto [mods, vk] = parseChord(chord);
  mBindings.remove(key(mods, vk));
  mOrder.removeAll(key(mods, vk));
}

void Hotkeys::clear() {
  mBindings.clear();
  mOrder.clear();
}

void Hotkeys::editKey(DWORD vk, bool terminalShift) {
  wchar_t name[64] = {};
  GetClassNameW(GetForegroundWindow(), name, 64);
  static const QStringList terminals{QStringLiteral("CASCADIA_HOSTING_WINDOW_CLASS"), QStringLiteral("ConsoleWindowClass"), QStringLiteral("mintty"),
                                     QStringLiteral("org.wezfurlong.wezterm"), QStringLiteral("com.mitchellh.ghostty")};
  sendCtrl(vk, terminalShift && terminals.contains(QString::fromWCharArray(name)));
}

void Hotkeys::type(const QString& text) {
  QList<INPUT> inputs;
  for (const QChar c : text)
    for (const DWORD up : {DWORD(0), DWORD(KEYEVENTF_KEYUP)}) {
      INPUT in{};
      in.type = INPUT_KEYBOARD;
      in.ki.wScan = c.unicode();
      in.ki.dwFlags = KEYEVENTF_UNICODE | up;
      in.ki.dwExtraInfo = kOwnInput;
      inputs << in;
    }
  if (!inputs.isEmpty()) SendInput(UINT(inputs.size()), inputs.data(), sizeof(INPUT));
}

void Hotkeys::voiceTyping() { tap({VK_LWIN, 'H'}); }

void Hotkeys::tap(const QList<DWORD>& keys) {
  QList<INPUT> inputs;
  auto add = [&inputs](DWORD key, bool up) {
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = WORD(key);
    in.ki.wScan = WORD(MapVirtualKeyW(key, MAPVK_VK_TO_VSC));
    in.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0) | (key == VK_LWIN || key == VK_RWIN || key == VK_RMENU || key == VK_RCONTROL ? KEYEVENTF_EXTENDEDKEY : 0);
    in.ki.dwExtraInfo = kOwnInput;
    inputs << in;
  };
  // The keys that got us here are still down (Alt + Space): with them it is another shortcut.
  add(kMaskKey, false); // an Alt let go of alone would open the window's menu
  add(kMaskKey, true);
  for (const DWORD key : {VK_LMENU, VK_RMENU, VK_LCONTROL, VK_RCONTROL, VK_LSHIFT, VK_RSHIFT, VK_LWIN, VK_RWIN})
    if (GetAsyncKeyState(int(key)) & 0x8000) add(key, true);
  for (const DWORD key : keys) add(key, false);
  for (auto key = keys.crbegin(); key != keys.crend(); ++key) add(*key, true);
  SendInput(UINT(inputs.size()), inputs.data(), sizeof(INPUT));
}

void Hotkeys::sendCtrl(DWORD vk, bool shift) {
  QList<INPUT> inputs;
  auto add = [&inputs](DWORD key, bool up) {
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = WORD(key);
    in.ki.wScan = WORD(MapVirtualKeyW(key, MAPVK_VK_TO_VSC));
    in.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0) | (key == VK_LWIN || key == VK_RWIN ? KEYEVENTF_EXTENDEDKEY : 0);
    in.ki.dwExtraInfo = kOwnInput;
    inputs << in;
  };
  auto tap = [&add](DWORD key) {
    add(key, false);
    add(key, true);
  };
  // With Win down the app would get Win + Ctrl + key: let go of it meanwhile. The mask
  // key keeps Start shut both times.
  const DWORD held = mSuperHeld;
  if (held) {
    tap(kMaskKey);
    add(held, true);
  }
  add(VK_CONTROL, false);
  if (shift) add(VK_SHIFT, false);
  tap(vk);
  if (shift) add(VK_SHIFT, true);
  add(VK_CONTROL, true);
  if (held) {
    add(held, false);
    tap(kMaskKey);
  }
  SendInput(UINT(inputs.size()), inputs.data(), sizeof(INPUT));
  // Let go on the keyboard in that very moment, it would stay down.
  if (held) QTimer::singleShot(60, this, [this, held] {
    if (mSuperHeld || !(GetAsyncKeyState(int(held)) & 0x8000)) return;
    tapMaskKey();
    INPUT up{};
    up.type = INPUT_KEYBOARD;
    up.ki.wVk = WORD(held);
    up.ki.dwFlags = KEYEVENTF_KEYUP | KEYEVENTF_EXTENDEDKEY;
    up.ki.dwExtraInfo = kOwnInput;
    SendInput(1, &up, sizeof(INPUT));
  });
}

bool Hotkeys::start() {
  mHook = SetWindowsHookExW(WH_KEYBOARD_LL, hookProc, GetModuleHandleW(nullptr), 0);
  if (!mHook) qWarning("hotkeys: SetWindowsHookEx failed (%lu)", GetLastError());
  else qInfo("hotkeys: %d bindings active", int(mBindings.size()));
  mMouseHook = SetWindowsHookExW(WH_MOUSE_LL, mouseProc, GetModuleHandleW(nullptr), 0);
  if (!mMouseHook) qWarning("hotkeys: mouse hook failed (%lu)", GetLastError());
  return mHook != nullptr;
}

quint8 Hotkeys::currentMods() const {
  quint8 mods = 0;
  auto held = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
  if (held(VK_LWIN) || held(VK_RWIN)) mods |= Super;
  if (held(VK_SHIFT)) mods |= Shift;
  if (held(VK_CONTROL)) mods |= Ctrl;
  if (held(VK_MENU)) mods |= Alt;
  return mods;
}

// Win released afterwards must not open Start. The tap at the release can come too late
// (Super + I: Windows is busy with the new layout), so one goes out now, with Win held.
void Hotkeys::superUsed() {
  if (!mSuperUsed) tapMaskKey();
  mSuperUsed = true;
}

bool Hotkeys::onKey(DWORD vk, bool down, bool injected) {
  Q_UNUSED(injected);
  if (vk == VK_LWIN || vk == VK_RWIN) {
    mSuperHeld = down ? vk : 0;
    if (!down && mSuperUsed) {
      mSuperUsed = false;
      tapMaskKey(); // Win released after one of our chords: don't open Start
    }
    return false;
  }
  if (vk == VK_LMENU || vk == VK_RMENU || vk == VK_MENU) {
    if (!down && mAltUsed) {
      mAltUsed = false;
      tapMaskKey(); // Alt released after Alt+Tab: the app's menu bar stays shut
    }
    return false;
  }
  if (!down) {
    if (vk == mOnceHeld) mOnceHeld = 0;
    return mGrabbed.remove(vk);
  }
  const quint8 mods = currentMods();
  if (static const QSet<DWORD> modifiers{VK_LCONTROL, VK_RCONTROL, VK_LSHIFT, VK_RSHIFT}; mGrab && !modifiers.contains(vk)) {
    mGrabbed.insert(vk);
    if (mods & Super) superUsed();
    QMetaObject::invokeMethod(this, [this, vk, mods] {
      if (const auto grab = mGrab) grab(vk, mods);
    }, Qt::QueuedConnection);
    return true;
  }
  auto it = mBindings.constFind(key(mods, vk));
  if (it == mBindings.cend()) return false;
  if (mods & Super) superUsed();
  if (mods & Alt) mAltUsed = true;
  if (it->once) {
    if (mOnceHeld == vk) return true;
    mOnceHeld = vk;
  }
  // Never run actions inside the hook: Windows drops hooks that take too long.
  auto action = it->action;
  QMetaObject::invokeMethod(this, [action] { action(); }, Qt::QueuedConnection);
  return true;
}

bool Hotkeys::onMouse(WPARAM message, const MSLLHOOKSTRUCT& info) {
  if (mDragButton) {
    if (message == WM_MOUSEMOVE) {
      // Moves come far faster than windows can follow: hand on only the latest point.
      mDragPoint = info.pt;
      if (!mMovePending && mDrag.move) {
        mMovePending = true;
        QMetaObject::invokeMethod(this, [this] {
          mMovePending = false;
          if (mDragButton) mDrag.move(mDragPoint);
        }, Qt::QueuedConnection);
      }
      return false; // the cursor itself must move
    }
    if (WPARAM(mDragButton) == message) {
      mDragButton = 0;
      const POINT at = info.pt;
      if (mDrag.end) QMetaObject::invokeMethod(this, [this, at] { mDrag.end(at); }, Qt::QueuedConnection);
      return true;
    }
    // The other button while dragging belongs to the chord: swallow it.
    return message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_LBUTTONUP || message == WM_RBUTTONUP;
  }
  if (message == WM_MOUSEMOVE) {
    if (mHover) {
      mHoverPoint = info.pt;
      if (!mHoverPending) {
        mHoverPending = true;
        QMetaObject::invokeMethod(this, [this] {
          mHoverPending = false;
          mHover(mHoverPoint);
        }, Qt::QueuedConnection);
      }
    }
    return false;
  }
  const quint8 mods = currentMods();
  if (!(mods & Super)) return false;
  if (message == WM_MOUSEWHEEL) {
    const short delta = short(HIWORD(info.mouseData));
    auto it = mBindings.constFind(key(mods, delta < 0 ? kWheelDown : kWheelUp));
    if (it == mBindings.cend()) return false;
    superUsed();
    auto action = it->action;
    QMetaObject::invokeMethod(this, [action] { action(); }, Qt::QueuedConnection);
    return true;
  }
  if ((message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN) && mods == Super && mDrag.begin) {
    const bool resize = message == WM_RBUTTONDOWN;
    if (!mDrag.begin(resize, info.pt)) return false;
    superUsed();
    mDragButton = resize ? WM_RBUTTONUP : WM_LBUTTONUP;
    mDragPoint = info.pt;
    return true;
  }
  return false;
}

} // namespace winakase::wm
