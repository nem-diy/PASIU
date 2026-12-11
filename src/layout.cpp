#include "layout.hpp"
#include "language.hpp"

#include <QBuffer>
#include <QColorSpace>
#include <QImageWriter>
#include <QIODevice>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace pasiu {
namespace {

int tilesFor(double extent, double printable, double step)
{
    if (extent <= printable) {
        return 1;
    }
    return 1 + int(std::ceil((extent - printable) / step - 1e-9));
}

QSize sheetGrid(QPointF extent, QSizeF area, double overlapPercent)
{
    const double fraction = 1.0 - overlapPercent / 100.0;
    return {tilesFor(extent.x(), area.width(), area.width() * fraction),
            tilesFor(extent.y(), area.height(), area.height() * fraction)};
}

QSize pagePixels(const Layout &layout)
{
    return QSize(qRound(layout.paperMm.width() * layout.dpi / 25.4),
                 qRound(layout.paperMm.height() * layout.dpi / 25.4));
}

int rasterBandHeight(QSize pixels)
{
    return std::max(1, std::min(pixels.height(), 4'000'000 / pixels.width()));
}

QImage renderBand(const Layout &layout, const QImage &source, int column, int row,
                  QSize pixels, int firstRow, int height)
{
    QImage page(pixels.width(), height, QImage::Format_RGB32);
    if (page.isNull()) {
        return page;
    }

    page.fill(Qt::white);
    const QRectF printable = layout.printableOnSheet();
    QPainter painter(&page);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.translate(0, -firstRow);
    painter.scale(pixels.width() / layout.paperMm.width(), pixels.height() / layout.paperMm.height());
    painter.setClipRect(printable);
    if (layout.printScale != QSizeF(1, 1)) {
        const QPointF center = printable.center();
        painter.translate(center);
        painter.scale(layout.printScale.width(), layout.printScale.height());
        painter.translate(-center);
        painter.setClipRect(printable, Qt::IntersectClip);
    }
    if (layout.collage.enabled) {
        const QRectF visible = painter.worldTransform().inverted().mapRect(QRectF(page.rect()));
        layout.collage.paint(painter, layout.collage.geometry(layout.paperMm, layout.marginsMm),
                             source, row, visible);
    } else {
        const QPointF tileOrigin = layout.printableAt(column, row).topLeft();
        painter.translate(printable.topLeft() - tileOrigin);
        painter.drawImage(layout.imageMm, source, layout.photoSample(source.size()));
    }
    painter.end();
    return layout.grayscale ? page.convertedTo(QImage::Format_Grayscale8) : page;
}

bool writeBytes(QIODevice &output, const QByteArray &bytes)
{
    return output.write(bytes) == bytes.size();
}

bool writeHexLines(QIODevice &output, QByteArrayView data)
{
    constexpr int lineBytes = 64;
    constexpr int batchBytes = 256 * lineBytes;
    QByteArray lines;
    lines.reserve(batchBytes * 2 + batchBytes / lineBytes);
    while (!data.isEmpty()) {
        const auto batch = data.first(std::min<qsizetype>(batchBytes, data.size()));
        const QByteArray hex = QByteArray::fromRawData(batch.data(), batch.size()).toHex();
        lines.resize(0);
        for (qsizetype offset = 0; offset < hex.size(); offset += 2 * lineBytes) {
            lines.append(hex.constData() + offset, std::min<qsizetype>(2 * lineBytes, hex.size() - offset));
            lines.append('\n');
        }
        if (!writeBytes(output, lines)) {
            return false;
        }
        data = data.sliced(batch.size());
    }
    return true;
}

QByteArray rasterHeader(const Layout &layout, const QByteArray &mediaName,
                        const QByteArray &mediaType, bool grayscale, int pageCount)
{
    // the pwg raster header is 1796 bytes and stores integers in big endian order
    QByteArray header(1796, 0);
    const auto setNumber = [&header](int offset, quint32 value) {
        qToBigEndian(value, header.data() + offset);
    };
    std::memcpy(header.data(), "PwgRaster", 9);
    std::memcpy(header.data() + 128, mediaType.constData(),
                std::size_t(std::min<qsizetype>(mediaType.size(), 63)));
    std::memcpy(header.data() + 1732, mediaName.constData(),
                std::size_t(std::min<qsizetype>(mediaName.size(), 63)));

    const QSize pixels = pagePixels(layout);
    const int channels = grayscale ? 1 : 3;
    setNumber(276, layout.dpi);
    setNumber(280, layout.dpi);
    setNumber(372, pixels.width());
    setNumber(376, pixels.height());
    setNumber(384, 8); // bits per color channel
    setNumber(388, channels * 8);
    setNumber(392, pixels.width() * channels);
    setNumber(400, grayscale ? 18 : 19); // sgray or srgb
    setNumber(420, channels);
    setNumber(452, pageCount);
    setNumber(456, 1); // cross feed transform
    setNumber(460, 1); // feed transform
    setNumber(480, 0x00ffffff); // white is the alternate primary for sgray and srgb
    return header;
}

void packRow(QByteArray &packed, const uchar *row, int width, int channels)
{
    const auto equalPixels = [row, channels](int first, int second) {
        return std::memcmp(row + first * channels, row + second * channels, channels) == 0;
    };

    packed.resize(0);
    for (int start = 0; start < width;) {
        int end = start + 1;
        while (end < width && end - start < 128 && equalPixels(start, end)) {
            ++end;
        }
        if (end - start > 1) {
            packed.append(char(end - start - 1));
            packed.append(reinterpret_cast<const char *>(row + start * channels), channels);
        } else {
            while (end < width && end - start < 128
                   && (end + 1 == width || !equalPixels(end, end + 1))) {
                ++end;
            }
            const int count = end - start;
            packed.append(char(count == 1 ? 0 : 257 - count));
            packed.append(reinterpret_cast<const char *>(row + start * channels), count * channels);
        }
        start = end;
    }
}

bool writeRasterPixels(QIODevice &output, const QImage &page, bool grayscale)
{
    const int channels = grayscale ? 1 : 3;
    const QImage pixels = page.convertToFormat(grayscale ? QImage::Format_Grayscale8
                                                          : QImage::Format_RGB888);
    if (pixels.isNull()) {
        return false;
    }

    const int rowBytes = pixels.width() * channels;
    QByteArray packed;
    packed.reserve(rowBytes + pixels.width() / 128 + 2);
    for (int row = 0; row < pixels.height();) {
        const uchar *line = pixels.constScanLine(row);
        int end = row + 1;
        while (end < pixels.height() && end - row < 256
               && std::memcmp(line, pixels.constScanLine(end), rowBytes) == 0) {
            ++end;
        }
        packRow(packed, line, pixels.width(), channels);
        if (!output.putChar(char(end - row - 1)) || !writeBytes(output, packed)) {
            return false;
        }
        row = end;
    }
    return true;
}

} // namespace

std::span<const PaperPreset> paperPresets()
{
    static constexpr PaperPreset sizes[] = {
        {"A0", "iso_a0_841x1189mm", {841, 1189}},
        {"A1", "iso_a1_594x841mm", {594, 841}},
        {"A2", "iso_a2_420x594mm", {420, 594}},
        {"A3", "iso_a3_297x420mm", {297, 420}},
        {"A4", "iso_a4_210x297mm", {210, 297}},
        {"A5", "iso_a5_148x210mm", {148, 210}},
        {"A6", "iso_a6_105x148mm", {105, 148}},
        {"A7", "iso_a7_74x105mm", {74, 105}},
        {"A8", "iso_a8_52x74mm", {52, 74}},
        {"A9", "iso_a9_37x52mm", {37, 52}},
        {"A10", "iso_a10_26x37mm", {26, 37}},
        {"Letter", "na_letter_8.5x11in", {215.9, 279.4}},
        {"Legal", "na_legal_8.5x14in", {215.9, 355.6}},
        {nullptr, "om_100x150mm", {100, 150}},
        {nullptr, "om_130x180mm", {130, 180}},
    };
    return sizes;
}

QString paperLabel(QSizeF size)
{
    const auto dimensions = QStringLiteral("%L1 × %L2 mm").arg(size.width()).arg(size.height());
    for (const PaperPreset &preset : paperPresets()) {
        if (preset.label && std::abs(preset.sizeMm.width() - size.width()) <= 0.05
            && std::abs(preset.sizeMm.height() - size.height()) <= 0.05) {
            return QString::fromLatin1(preset.label) + QStringLiteral(" · ") + dimensions;
        }
    }
    return dimensions;
}

QRectF Layout::photoSample(QSize pixels) const
{
    if (pixels.isEmpty() || imageMm.isEmpty()) {
        return {};
    }
    const QSizeF size = imageMm.size().scaled(QSizeF(pixels), Qt::KeepAspectRatio) / cropZoom;
    return {(pixels.width() - size.width()) * cropPosition.x(),
            (pixels.height() - size.height()) * cropPosition.y(), size.width(), size.height()};
}

QRectF Layout::printableOnSheet() const
{
    return QRectF(QPointF(), paperMm).marginsRemoved(marginsMm);
}

QSize Layout::grid() const
{
    if (collage.enabled) {
        return {1, std::max(1, collage.pages(collage.geometry(paperMm, marginsMm)))};
    }
    const QSizeF area = printableOnSheet().size();
    if (!poster || area.width() < 1 || area.height() < 1) {
        return {1, 1};
    }
    return sheetGrid(imageMm.bottomRight(), area, overlapPercent);
}

std::optional<QPointF> Layout::centeredPhotoPosition() const
{
    const QSizeF area = printableOnSheet().size();
    if (collage.enabled || imageMm.isEmpty() || area.width() < 1 || area.height() < 1) {
        return std::nullopt;
    }
    // ignore old offsets so empty sheets do not affect centering
    const QPointF extent(imageMm.width(), imageMm.height());
    const QSize sheets = poster ? sheetGrid(extent, area, overlapPercent) : QSize(1, 1);
    if (qint64(sheets.width()) * sheets.height() > MaxSheets) {
        return std::nullopt;
    }
    const QPointF end = printableAt(sheets.width() - 1, sheets.height() - 1).bottomRight();
    const QPointF remaining = end - extent;
    if (remaining.x() < -1e-6 || remaining.y() < -1e-6) {
        return std::nullopt;
    }
    return QPointF(std::max(0.0, remaining.x()) / 2, std::max(0.0, remaining.y()) / 2);
}

QRectF Layout::printableAt(int column, int row) const
{
    const QSizeF area = printableOnSheet().size();
    const double fraction = 1.0 - overlapPercent / 100.0;
    return QRectF(QPointF(column * area.width() * fraction, row * area.height() * fraction), area);
}

QRectF Layout::sheetAt(int column, int row) const
{
    return printableAt(column, row).marginsAdded(marginsMm);
}

QString Layout::validate(const QImage &image) const
{
    if (image.isNull()) {
        return text("Open a photo or scan an image.");
    }
    const QSizeF area = printableOnSheet().size();
    if (area.width() < 1 || area.height() < 1) {
        return text("The margins leave no printable area.");
    }
    if (collage.enabled && !collage.geometry(paperMm, marginsMm).capacity()) {
        return text("The collage does not fit on this sheet. Check the tile size, grid, margins and spacing.");
    }
    if (!collage.enabled && !poster && (imageMm.right() > area.width() + 1e-6
                    || imageMm.bottom() > area.height() + 1e-6)) {
        return text("The photo extends past the printable area. Fit it to the sheet or enable tiling.");
    }
    const QSize sheets = grid();
    if (qint64(sheets.width()) * sheets.height() > MaxSheets) {
        return text("The layout exceeds the limit of %L1 sheets. Reduce the dimensions or overlap.")
            .arg(MaxSheets);
    }
    const QSize pixels = pagePixels(*this);
    if (pixels.isEmpty() || qint64(pixels.width()) * pixels.height() > 160'000'000) {
        return text("A sheet exceeds 160 million pixels. Lower the output DPI.");
    }
    return {};
}

QString paintSheets(QPainter &painter, QPagedPaintDevice &device, const Layout &layout, const QImage &source,
                    std::optional<QPoint> sheet)
{
    const QPoint start = sheet.value_or(QPoint());
    const QSize sheets = sheet ? QSize(1, 1) : layout.grid();
    const QSize pixels = pagePixels(layout);
    const int rowsPerBand = rasterBandHeight(pixels);
    const double sheetWidth = layout.paperMm.width() * device.logicalDpiX() / 25.4;
    const double scale = (layout.paperMm.height() * device.logicalDpiY() / 25.4) / pixels.height();
    for (int row = 0; row < sheets.height(); ++row) {
        for (int column = 0; column < sheets.width(); ++column) {
            if ((row != 0 || column != 0) && !device.newPage()) {
                return text("Could not start the next page.");
            }
            for (int firstRow = 0; firstRow < pixels.height(); firstRow += rowsPerBand) {
                const int height = std::min(rowsPerBand, pixels.height() - firstRow);
                const QImage band = renderBand(layout, source, start.x() + column, start.y() + row,
                                               pixels, firstRow, height);
                if (band.isNull()) {
                    return text("There is not enough memory for the page. Lower the output DPI.");
                }
                painter.drawImage(QRectF(0, firstRow * scale, sheetWidth, height * scale), band);
            }
        }
    }
    return {};
}

QString writePdf(QIODevice &output, const Layout &layout, const QImage &source, std::optional<QPoint> sheet)
{
    if (const QString error = layout.validate(source); !error.isEmpty()) {
        return error;
    }

    QPdfWriter pdf(&output);
    pdf.setCreator(QStringLiteral("PASIU"));
    pdf.setPageSize(QPageSize(layout.paperMm, QPageSize::Millimeter, QString(), QPageSize::ExactMatch));
    pdf.setPageMargins(QMarginsF(), QPageLayout::Millimeter);
    pdf.setResolution(layout.dpi);
    QPainter painter;
    if (!painter.begin(&pdf)) {
        return text("Could not create the PDF.");
    }

    const auto error = paintSheets(painter, pdf, layout, source, sheet);
    if (!error.isEmpty()) {
        return error;
    }
    return painter.end() ? QString() : text("Could not save the PDF.");
}

QString writeImageSheet(QIODevice &output, const Layout &layout, const QImage &source,
                        int column, int row, const QByteArray &format)
{
    const QSize pixels = pagePixels(layout);
    QImage sheet = renderBand(layout, source, column, row, pixels, 0, pixels.height());
    if (sheet.isNull()) {
        return text("There is not enough memory for the page. Lower the output DPI.");
    }
    const int dotsPerMeter = qRound(layout.dpi / 0.0254);
    sheet.setDotsPerMeterX(dotsPerMeter);
    sheet.setDotsPerMeterY(dotsPerMeter);
    QImageWriter writer(&output, format);
    if (!layout.grayscale) {
        sheet.setColorSpace(QColorSpace(QColorSpace::SRgb));
    }
    if (format == "jpeg") {
        writer.setQuality(100);
    }
    return writer.write(sheet) ? QString() : writer.errorString();
}

QString writePostScript(QIODevice &output, const Layout &layout, const QImage &source)
{
    if (const QString error = layout.validate(source); !error.isEmpty()) {
        return error;
    }
    const QSize pixels = pagePixels(layout);
    const QSize sheets = layout.grid();
    const QSizeF points = layout.paperMm * (72.0 / 25.4);
    const QByteArray pageWidth = QByteArray::number(points.width(), 'f', 6);
    const QByteArray pageHeight = QByteArray::number(points.height(), 'f', 6);
    const QByteArray colorSpace = layout.grayscale ? "/DeviceGray" : "/DeviceRGB";
    const QByteArray decode = layout.grayscale ? "[0 1]" : "[0 1 0 1 0 1]";
    const auto writeError = [&output] {
        return text("Could not write the PostScript document. %1").arg(output.errorString());
    };
    if (!writeBytes(output, "%!PS-Adobe-3.0\n%%Creator: PASIU\n%%LanguageLevel: 2\n%%Pages: "
                    + QByteArray::number(sheets.width() * sheets.height())
                    + "\n%%EndComments\n<< /PageSize [" + pageWidth + ' ' + pageHeight + "] >> setpagedevice\n")) {
        return writeError();
    }
    const int rowsPerBand = rasterBandHeight(pixels);
    int page = 0;
    for (int row = 0; row < sheets.height(); ++row) {
        for (int column = 0; column < sheets.width(); ++column) {
            const QByteArray number = QByteArray::number(++page);
            if (!writeBytes(output, "%%Page: " + number + ' ' + number + '\n' + colorSpace + " setcolorspace\n")) {
                return writeError();
            }
            for (int firstRow = 0; firstRow < pixels.height(); firstRow += rowsPerBand) {
                const int height = std::min(rowsPerBand, pixels.height() - firstRow);
                const QImage band = renderBand(layout, source, column, row, pixels, firstRow, height);
                if (band.isNull()) {
                    return text("There is not enough memory for the page. Lower the output DPI.");
                }
                QBuffer compressed;
                compressed.open(QIODevice::WriteOnly);
                QImageWriter writer(&compressed, QByteArrayLiteral("jpeg"));
                writer.setQuality(100);
                if (!writer.write(band)) {
                    return writer.errorString();
                }
                const QByteArray widthPx = QByteArray::number(pixels.width());
                const QByteArray heightPx = QByteArray::number(height);
                const QByteArray bottom = QByteArray::number(points.height() * (pixels.height() - firstRow - height)
                                                              / pixels.height(), 'f', 6);
                const QByteArray bandHeight = QByteArray::number(points.height() * height / pixels.height(), 'f', 6);
                if (!writeBytes(output, "gsave\n0 " + bottom + " translate\n" + pageWidth + ' ' + bandHeight
                    + " scale\n<< /ImageType 1 /Width " + widthPx + " /Height " + heightPx
                    + " /ImageMatrix [" + widthPx + " 0 0 -" + heightPx + " 0 " + heightPx + "]"
                      " /BitsPerComponent 8 /Decode " + decode
                    + " /DataSource currentfile /ASCIIHexDecode filter /DCTDecode filter >> image\n")) {
                    return writeError();
                }
                if (!writeHexLines(output, compressed.data())) {
                    return writeError();
                }
                if (!writeBytes(output, QByteArrayLiteral(">\ngrestore\n"))) {
                    return writeError();
                }
            }
            if (!writeBytes(output, QByteArrayLiteral("showpage\n"))) {
                return writeError();
            }
        }
    }
    return writeBytes(output, QByteArrayLiteral("%%EOF\n")) ? QString() : writeError();
}

QString writePwgRaster(QIODevice &output, const Layout &layout, const QImage &source,
                       const QByteArray &mediaName, const QByteArray &mediaType, bool grayscale)
{
    if (const QString error = layout.validate(source); !error.isEmpty()) {
        return error;
    }
    if (!writeBytes(output, QByteArrayLiteral("RaS2"))) {
        return output.errorString();
    }

    const QSize sheets = layout.grid();
    const QSize pixels = pagePixels(layout);
    const int rowsPerBand = rasterBandHeight(pixels);
    const auto header = rasterHeader(layout, mediaName, mediaType, grayscale, sheets.width() * sheets.height());
    for (int row = 0; row < sheets.height(); ++row) {
        for (int column = 0; column < sheets.width(); ++column) {
            if (!writeBytes(output, header)) {
                return output.errorString();
            }
            for (int firstRow = 0; firstRow < pixels.height(); firstRow += rowsPerBand) {
                const int height = std::min(rowsPerBand, pixels.height() - firstRow);
                const QImage band = renderBand(layout, source, column, row, pixels, firstRow, height);
                if (!band.isNull() && writeRasterPixels(output, band, grayscale)) {
                    continue;
                }
                return text("Could not prepare the raster. Check free disk space or lower the output DPI.");
            }
        }
    }
    return {};
}

} // namespace pasiu
