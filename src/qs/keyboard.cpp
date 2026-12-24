#include "keyboard.h"

#include "wm/wm.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QStringList>

#include <windows.h>

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.System.UserProfile.h>

namespace winakase::qs::keyboard {
namespace {

const QString kName = QStringLiteral("windows-keyboard");

struct Layout {
  HKL handle;
  QString code; // "en"
  QString name; // "English (United States)"
};

QString localeText(HKL layout, LCTYPE what) {
  wchar_t text[128] = {};
  const LCID locale = MAKELCID(LOWORD(reinterpret_cast<quintptr>(layout)), SORT_DEFAULT);
  return GetLocaleInfoW(locale, what, text, 128) ? QString::fromWCharArray(text) : QString();
}

// The languages in the user's settings. Remote sessions leave others loaded, which nobody
// chose. Empty when Windows doesn't say.
QList<LANGID> chosen() {
  QList<LANGID> ids;
  try {
    for (const auto& tag : winrt::Windows::System::UserProfile::GlobalizationPreferences::Languages())
      if (const LCID id = LocaleNameToLCID(tag.c_str(), 0)) ids << LANGIDFROMLCID(id);
  } catch (const winrt::hresult_error&) {
  }
  return ids;
}

QList<Layout> layouts() {
  HKL handles[64];
  const int count = GetKeyboardLayoutList(64, handles);
  // Asked for on every change: worked out again only when the loaded ones differ.
  static QList<HKL> known;
  static QList<Layout> answer;
  const QList<HKL> loaded(handles, handles + count);
  if (!answer.isEmpty() && loaded == known) return answer;
  known = loaded;
  QList<Layout> found;
  for (int i = 0; i < count; i++) {
    Layout l{handles[i], localeText(handles[i], LOCALE_SISO639LANGNAME), localeText(handles[i], LOCALE_SENGLISHDISPLAYNAME)};
    if (l.code.isEmpty()) l.code = QStringLiteral("l%1").arg(i + 1);
    if (l.name.isEmpty()) l.name = QStringLiteral("Layout %1").arg(i + 1);
    found << l;
  }
  const auto ids = chosen();
  QList<Layout> wanted;
  for (const auto& l : std::as_const(found))
    if (ids.contains(LOWORD(reinterpret_cast<quintptr>(l.handle)))) wanted << l;
  answer = wanted.isEmpty() ? found : wanted;
  return answer;
}

// The window being typed in: a click on the bar may have made the bar the foreground.
HWND typedIn() {
  // Tests: a window of theirs, so that nobody's focus has to be taken.
  static const HWND test = reinterpret_cast<HWND>(quintptr(qEnvironmentVariable("WINAKASE_TYPED_IN").toULongLong()));
  if (test && IsWindow(test)) return test;
  HWND window = GetForegroundWindow();
  DWORD pid = 0;
  GetWindowThreadProcessId(window, &pid);
  if (window && pid != GetCurrentProcessId()) return window;
  auto* wm = wm::WindowManager::instance();
  const HWND active = wm ? wm->activeWindow() : nullptr;
  return active ? active : window;
}

// Windows keeps a layout per thread (or one for all, by the user's setting).
int current(const QList<Layout>& all) {
  const HKL now = GetKeyboardLayout(GetWindowThreadProcessId(typedIn(), nullptr));
  for (int i = 0; i < all.size(); i++) if (all[i].handle == now) return i;
  for (int i = 0; i < all.size(); i++)
    if (LOWORD(reinterpret_cast<quintptr>(all[i].handle)) == LOWORD(reinterpret_cast<quintptr>(now))) return i;
  for (int i = 0; i < all.size(); i++)
    if (PRIMARYLANGID(LOWORD(reinterpret_cast<quintptr>(all[i].handle))) == PRIMARYLANGID(LOWORD(reinterpret_cast<quintptr>(now)))) return i;
  return -1;
}

} // namespace

QByteArray devicesJson() {
  const auto all = layouts();
  if (all.isEmpty()) return "[]";
  const int at = qMax(0, current(all));
  QStringList codes;
  for (const auto& l : all) codes << l.code;
  return QJsonDocument(QJsonArray{QJsonObject{{QStringLiteral("name"), kName}, {QStringLiteral("layout"), codes.join(QLatin1Char(','))},
                                              {QStringLiteral("active_keymap"), all[at].name}, {QStringLiteral("active_layout_index"), at},
                                              {QStringLiteral("main"), true}}}).toJson(QJsonDocument::Compact);
}

QByteArray xkbList() {
  QByteArray out = "layouts:\n";
  for (const auto& l : layouts())
    out += "- layout: '" + l.code.toUtf8() + "'\n  variant: ''\n  brief: '" + l.code.toUtf8() + "'\n  description: " + l.name.toUtf8() + '\n';
  return out;
}

bool switchTo(const QString& which) {
  const auto all = layouts();
  const HWND window = typedIn();
  if (all.isEmpty() || !window) return false;
  const int count = int(all.size()), at = qMax(0, current(all));
  bool ok = true;
  const int to = which == QLatin1String("next") ? (at + 1) % count : which == QLatin1String("prev") ? (at + count - 1) % count : which.toInt(&ok);
  if (!ok || to < 0 || to >= count) return false;
  return PostMessageW(window, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(all[to].handle));
}

QString changed() {
  static HKL last = nullptr;
  static int lastCount = 0;
  const HKL now = GetKeyboardLayout(GetWindowThreadProcessId(typedIn(), nullptr));
  const int count = GetKeyboardLayoutList(0, nullptr);
  if (!now || (now == last && count == lastCount)) return {};
  last = now;
  lastCount = count;
  const auto all = layouts();
  const int at = current(all);
  qInfo("keyboard: %s (0x%llx)", at < 0 ? "unknown layout" : qPrintable(all[at].name), static_cast<unsigned long long>(reinterpret_cast<quintptr>(now)));
  return at < 0 ? QString() : kName + QLatin1Char(',') + all[at].name;
}

} // namespace winakase::qs::keyboard
