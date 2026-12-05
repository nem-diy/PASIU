#include "scanpages.hpp"
#include "language.hpp"

#include <QImageReader>
#include <algorithm>

namespace pasiu {

QString appendScanPages(QImageReader &reader, QList<QImage> &pages)
{
    reader.setAutoTransform(true);
    const int count = std::max(1, reader.imageCount());
    QList<QImage> decoded;
    for (int page = 0; page < count; ++page) {
        if (page && !reader.jumpToImage(page)) return reader.errorString();
        const QSize size = reader.size();
        if (qint64(size.width()) * size.height() > 60'000'000) {
            return text("The scan exceeds 60 million pixels. Lower the DPI or choose a smaller area.");
        }
        QImage image = reader.read();
        if (image.isNull()) return reader.errorString();
        decoded.append(std::move(image));
    }
    pages.append(std::move(decoded));
    return {};
}

} // namespace pasiu
