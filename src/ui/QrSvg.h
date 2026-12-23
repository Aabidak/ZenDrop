#pragma once

#include <QString>

namespace zendrop {

// Compact zero-dependency ISO/IEC 18004 QR Code (Byte mode, ECC Level L, Versions 1..10) SVG generator
class QrSvg {
public:
    static QString encodeToSvgDataUri(const QString& text,
                                      const QString& fgHex = QStringLiteral("#0f172a"),
                                      const QString& bgHex = QStringLiteral("#ffffff"));
};

} // namespace zendrop
