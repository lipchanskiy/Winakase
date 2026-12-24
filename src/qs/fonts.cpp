#include "fonts.h"

#include "../paths.h"
#include "themeapps.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSaveFile>

#include <cstring>

namespace winakase::qs::fonts {
namespace {

QString file() { return paths().home + QStringLiteral("/.config/fontconfig/fonts.conf"); }

QString chosen() {
  QFile f(file());
  if (!f.open(QIODevice::ReadOnly)) return {};
  static const QRegularExpression edit(QStringLiteral(R"re(<edit name="family"[^>]*>\s*<string>([^<]+)</string>)re"));
  QString name = edit.match(QString::fromUtf8(f.readAll())).captured(1).trimmed();
  for (const auto& [entity, sign] : {std::pair{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&amp;", "&"}})
    name.replace(QLatin1String(entity), QLatin1String(sign));
  return name;
}

QString gMonospace;

void takeFontAnew(QQuickItem* item) {
  if (const QVariant value = item->property("font"); value.typeId() == QMetaType::QFont) {
    const QFont font = value.value<QFont>();
    if (font.families().contains(QLatin1String("monospace"))) {
      QFont other = font;
      other.setFamily(QStringLiteral("Segoe UI"));
      item->setProperty("font", other);
      item->setProperty("font", font);
    }
  }
  for (QQuickItem* child : item->childItems()) takeFontAnew(child);
}

} // namespace

void useMonospace() {
  QString nerd;
  for (const char* family : {"JetBrainsMono Nerd Font", "JetBrainsMono NF", "JetBrainsMonoNL Nerd Font", "JetBrainsMonoNL NF"}) {
    if (!QFontDatabase::hasFamily(QLatin1String(family))) continue;
    nerd = QLatin1String(family);
    break;
  }
  const QString own = chosen();
  gMonospace = !own.isEmpty() && QFontDatabase::hasFamily(own) ? own : nerd;
  const QString alias = QStringLiteral("monospace");
  QFont::removeSubstitutions(alias);
  if (gMonospace.isEmpty()) return;
  QFont::insertSubstitution(alias, gMonospace);
  if (nerd.isEmpty() || nerd == gMonospace) return;
  QFont::insertSubstitution(alias, nerd);
  QFont::removeSubstitutions(gMonospace);
  QFont::insertSubstitution(gMonospace, nerd);
}

QString monospace() { return gMonospace; }

QStringList list() {
  QStringList names;
  static const QRegularExpression no(QStringLiteral("emoji|signwriting|omarchy|winakase"), QRegularExpression::CaseInsensitiveOption);
  for (const QString& family : QFontDatabase::families(QFontDatabase::Latin))
    if (QFontDatabase::isFixedPitch(family) && !QFontDatabase::isPrivateFamily(family) && !family.startsWith(QLatin1Char('@')) && !no.match(family).hasMatch()) names << family;
  // One line for a font: not its weights, which Windows also lists as families, nor a Nerd
  // Font's short names beside the long ones, nor the bitmap fonts of old.
  static const QRegularExpression weight(QStringLiteral(" (Thin|ExtraLight|Light|SemiLight|Medium|SemiBold|Bold|ExtraBold|Black)$"));
  const QStringList all = names;
  names.removeIf([&all](const QString& family) {
    QString plain = family, whole;
    plain.remove(weight);
    if (plain != family && all.contains(plain)) return true;
    for (const auto& [brief, full] : {std::pair{" NFM", " Nerd Font Mono"}, {" NFP", " Nerd Font Propo"}, {" NF", " Nerd Font"}})
      if (plain.endsWith(QLatin1String(brief)) && all.contains(whole = plain.chopped(qsizetype(strlen(brief))) + QLatin1String(full))) return true;
    return !QFontDatabase::isSmoothlyScalable(family);
  });
  names.sort(Qt::CaseInsensitive);
  return names;
}

bool set(const QString& wanted, QString& error) {
  // The Nerd Fonts name themselves shorter to Windows: "FiraCode Nerd Font" is "FiraCode NF".
  QString family, brief = wanted;
  brief.replace(QLatin1String(" Nerd Font Mono"), QLatin1String(" NFM")).replace(QLatin1String(" Nerd Font"), QLatin1String(" NF"));
  for (const QString& f : QFontDatabase::families())
    if (!f.compare(wanted, Qt::CaseInsensitive) || (family.isEmpty() && !f.compare(brief, Qt::CaseInsensitive))) family = f;
  if (family.isEmpty()) {
    error = QStringLiteral("Font '%1' not found.").arg(wanted);
    return false;
  }
  QDir().mkpath(QFileInfo(file()).path());
  QSaveFile f(file());
  const QByteArray text = "<?xml version=\"1.0\"?>\n<!DOCTYPE fontconfig SYSTEM \"fonts.dtd\">\n<fontconfig>\n  <match target=\"pattern\">\n"
                          "    <test name=\"family\" qual=\"any\">\n      <string>monospace</string>\n    </test>\n"
                          "    <edit name=\"family\" mode=\"prepend_first\" binding=\"strong\">\n      <string>" +
                          family.toHtmlEscaped().toUtf8() + "</string>\n    </edit>\n  </match>\n</fontconfig>\n";
  if (!f.open(QIODevice::WriteOnly) || f.write(text) != text.size() || !f.commit()) {
    error = QStringLiteral("cannot write %1").arg(QDir::toNativeSeparators(file()));
    return false;
  }
  useMonospace();
  // What is on the screen keeps the glyphs it was drawn with. A change to the list of fonts
  // (one of ours, once more) empties Qt's cache of them, and each text takes its font anew;
  // its binding to the shell's Style stays.
  QFontDatabase::addApplicationFont(paths().resources + QStringLiteral("/branding/fonts/winakase-symbols.ttf"));
  for (QWindow* window : QGuiApplication::allWindows())
    if (auto* quick = qobject_cast<QQuickWindow*>(window)) takeFontAnew(quick->contentItem());
  return themeapps::terminalFont(family, error);
}

} // namespace winakase::qs::fonts
