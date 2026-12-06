#pragma once

#include <QImage>
#include <QString>

namespace lumix {

// Self-contained ISO/IEC 18004 QR Code encoder (Byte mode, ECC Level L, Versions 1..6).
// Generates crisp scannable QR codes for local phone URLs without external dependencies.
class QrGenerator {
public:
    static QImage encodeToImage(const QString &text, int pixelScale = 6, int quietZone = 4);
};

} // namespace lumix
