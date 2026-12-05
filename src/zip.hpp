#pragma once

#include <QIODevice>
#include <QList>

namespace pasiu {

class ZipWriter
{
public:
    explicit ZipWriter(QIODevice &output);
    QString add(const QByteArray &name, QIODevice &file);
    QString finish();

private:
    struct Entry
    {
        QByteArray name;
        quint32 size;
        quint32 crc;
        quint64 offset;
    };

    QIODevice &output_;
    QList<Entry> entries_;
    QByteArray timestamp_;
};

} // namespace pasiu
