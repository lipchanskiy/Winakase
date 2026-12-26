#pragma once

#include <QImage>
#include <QString>

namespace winakase::qs::qr {

// What the QR code in the picture says; empty when none can be read. For codes on a screen:
// any size, turned or in light on dark, but not photographed at a slant.
QString read(const QImage& picture);

} // namespace winakase::qs::qr
