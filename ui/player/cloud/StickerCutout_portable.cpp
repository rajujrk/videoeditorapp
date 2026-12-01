#include "cloud/StickerCutout.h"

#include <QImage>

bool cutOutSticker(const QString& path, QString* error)
{
    const QImage img(path);
    if (img.isNull()) {
        if (error) *error = QStringLiteral("cannot read image");
        return false;
    }
    // Keep images that already carry transparency; automatic subject lifting uses Apple Vision on macOS.
    if (img.hasAlphaChannel())
        return true;
    if (error) *error = QStringLiteral("Automatic sticker cutout requires Apple Vision on macOS");
    return false;
}
