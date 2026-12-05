#include "zip.hpp"
#include "language.hpp"

#include <QDateTime>
#include <QtEndian>
#include <algorithm>
#include <array>
#include <limits>

namespace pasiu {
namespace {

constexpr quint32 Zip32Limit = std::numeric_limits<quint32>::max();
constexpr quint16 ZipCountLimit = std::numeric_limits<quint16>::max();
constexpr quint16 Utf8Names = 1 << 11;

constexpr auto makeCrcTable()
{
    std::array<quint32, 256> table{};
    for (quint32 index = 0; index < table.size(); ++index) {
        quint32 value = index;
        for (int bit = 0; bit < 8; ++bit) {
            value = (value >> 1) ^ ((value & 1) ? 0xedb88320u : 0u);
        }
        table[index] = value;
    }
    return table;
}

template<typename Integer>
void append(QByteArray &bytes, Integer value)
{
    char encoded[sizeof(Integer)];
    qToLittleEndian(value, encoded);
    bytes.append(encoded, sizeof encoded);
}

QString archiveError(const QIODevice &output)
{
    return text("Could not write the ZIP archive. %1").arg(output.errorString());
}

QByteArray localTimestamp()
{
    const auto now = QDateTime::currentDateTime();
    const QDate date = now.date();
    const QTime time = now.time();
    const auto dosDate = quint16(((std::clamp(date.year(), 1980, 2107) - 1980) << 9)
                                 | (date.month() << 5) | date.day());
    const auto dosTime = quint16((time.hour() << 11) | (time.minute() << 5) | (time.second() / 2));
    QByteArray result;
    append(result, dosTime);
    append(result, dosDate);
    return result;
}

void appendEntryFields(QByteArray &header, quint16 version, const QByteArray &timestamp, quint32 crc, quint32 size)
{
    append(header, version);
    append(header, Utf8Names);
    append(header, quint16(0)); // input is already compressed
    header += timestamp;
    append(header, crc);
    append(header, size);
    append(header, size);
}

} // namespace

ZipWriter::ZipWriter(QIODevice &output) : output_(output), timestamp_(localTimestamp())
{
}

QString ZipWriter::add(const QByteArray &name, QIODevice &file)
{
    if (file.size() < 0 || file.size() >= Zip32Limit || name.isEmpty() || name.size() > ZipCountLimit) {
        return text("A sheet is too large to archive.");
    }
    if (!file.seek(0)) {
        return file.errorString();
    }
    static constexpr auto crcTable = makeCrcTable();
    char buffer[64 * 1024];
    quint32 crc = 0xffffffffu;
    while (!file.atEnd()) {
        const qint64 size = file.read(buffer, sizeof buffer);
        if (size <= 0) {
            return file.errorString();
        }
        for (qint64 index = 0; index < size; ++index) {
            crc = crcTable[(crc ^ quint8(buffer[index])) & 0xff] ^ (crc >> 8);
        }
    }
    if (!file.seek(0)) {
        return file.errorString();
    }
    const Entry entry{name, quint32(file.size()), ~crc, quint64(output_.pos())};
    QByteArray header("PK\x03\x04", 4);
    appendEntryFields(header, entry.offset >= Zip32Limit ? 45 : 20, timestamp_, entry.crc, entry.size);
    append(header, quint16(name.size()));
    append(header, quint16(0)); // local extra field length
    header += name;
    if (output_.write(header) != header.size()) {
        return archiveError(output_);
    }
    while (!file.atEnd()) {
        const qint64 size = file.read(buffer, sizeof buffer);
        if (size <= 0) {
            return file.errorString();
        }
        if (output_.write(buffer, size) != size) {
            return archiveError(output_);
        }
    }
    entries_.append(entry);
    return {};
}

QString ZipWriter::finish()
{
    const auto centralOffset = quint64(output_.pos());
    for (const Entry &entry : std::as_const(entries_)) {
        const bool largeOffset = entry.offset >= Zip32Limit;
        QByteArray entryRecord("PK\x01\x02", 4);
        append(entryRecord, quint16(largeOffset ? 45 : 20));
        appendEntryFields(entryRecord, largeOffset ? 45 : 20, timestamp_, entry.crc, entry.size);
        append(entryRecord, quint16(entry.name.size()));
        append(entryRecord, quint16(largeOffset ? 12 : 0)); // extra field length for the zip64 offset
        append(entryRecord, quint16(0)); // file comment length
        append(entryRecord, quint16(0)); // disk where the entry starts
        append(entryRecord, quint16(0)); // internal file attributes
        append(entryRecord, quint32(0)); // external file attributes
        append(entryRecord, largeOffset ? Zip32Limit : quint32(entry.offset));
        entryRecord += entry.name;
        if (largeOffset) {
            append(entryRecord, quint16(0x0001));
            append(entryRecord, quint16(8));
            append(entryRecord, entry.offset);
        }
        if (output_.write(entryRecord) != entryRecord.size()) {
            return archiveError(output_);
        }
    }
    const auto centralEnd = quint64(output_.pos());
    const quint64 centralSize = centralEnd - centralOffset;
    const auto count = quint64(entries_.size());
    QByteArray footer;
    if (count >= ZipCountLimit || centralSize >= Zip32Limit || centralOffset >= Zip32Limit) {
        footer.append("PK\x06\x06", 4);
        append(footer, quint64(44)); // size of the rest of this record
        append(footer, quint16(45));
        append(footer, quint16(45));
        append(footer, quint32(0)); // current disk
        append(footer, quint32(0)); // disk where the central directory starts
        append(footer, count);
        append(footer, count);
        append(footer, centralSize);
        append(footer, centralOffset);
        footer.append("PK\x06\x07", 4);
        append(footer, quint32(0));
        append(footer, centralEnd);
        append(footer, quint32(1));
    }
    footer.append("PK\x05\x06", 4);
    append(footer, quint16(0));
    append(footer, quint16(0));
    const auto count16 = quint16(std::min<quint64>(count, ZipCountLimit));
    append(footer, count16);
    append(footer, count16);
    append(footer, quint32(std::min<quint64>(centralSize, Zip32Limit)));
    append(footer, quint32(std::min<quint64>(centralOffset, Zip32Limit)));
    append(footer, quint16(0)); // archive comment length
    return output_.write(footer) == footer.size() ? QString() : archiveError(output_);
}

} // namespace pasiu
