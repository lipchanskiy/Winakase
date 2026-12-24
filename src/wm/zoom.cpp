#include "zoom.h"

#include <QCoreApplication>
#include <QTimer>

#include <windows.h>
#include <magnification.h>

namespace winakase::wm {
namespace {

double gFactor = 1;
QTimer* gFollow = nullptr;
POINT gLast{-1, -1};

bool apply(bool force) {
  POINT p{};
  if (!GetCursorPos(&p) || (!force && p.x == gLast.x && p.y == gLast.y)) return true;
  gLast = p;
  // The point under the pointer stays where it is.
  const int left = GetSystemMetrics(SM_XVIRTUALSCREEN), top = GetSystemMetrics(SM_YVIRTUALSCREEN);
  const double part = 1 - 1 / gFactor;
  return MagSetFullscreenTransform(float(gFactor), left + int((p.x - left) * part), top + int((p.y - top) * part));
}

void set(double factor) {
  gFactor = qBound(1.0, factor, 10.0);
  if (!magnifier() || !apply(true)) {
    qWarning("zoom: Windows refused (%lu)", GetLastError());
    gFactor = 1;
  }
  if (!gFollow) {
    gFollow = new QTimer(qApp);
    gFollow->setInterval(15);
    QObject::connect(gFollow, &QTimer::timeout, qApp, [] { apply(false); });
  }
  if (gFactor > 1) gFollow->start();
  else gFollow->stop();
}

} // namespace

bool magnifier() {
  static const bool ready = MagInitialize();
  return ready;
}

void zoomBy(double add) { set(gFactor + add); }
void zoomReset() {
  if (gFactor > 1) set(1);
}

} // namespace winakase::wm
