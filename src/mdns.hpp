#pragma once

#include <QHash>
#include <QHostAddress>
#include <QSet>
#include <QUrl>

namespace pasiu {

struct MdnsDevice { QString name; QUrl url; };

class MdnsBrowse {
public:
    explicit MdnsBrowse(bool scanners, quint16 transaction);
    QList<QByteArray> questions();
    void receive(const QByteArray &message);
    QList<MdnsDevice> devices(uint interfaceIndex) const;

private:
    struct Service {
        QString name;
        QByteArray type;
        QByteArray host;
        QString path;
        quint16 port = 0;
        bool hasTxt = false;
    };
    QList<QByteArray> types_;
    QHash<QByteArray, Service> services_;
    QHash<QByteArray, QHostAddress> hosts_;
    QSet<QByteArray> requested_;
    quint16 transaction_;
};

} // namespace pasiu
