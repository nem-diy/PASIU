#include "discovery.hpp"
#include "mdns.hpp"

#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QUdpSocket>
#include <QVariant>
#include <vector>

namespace pasiu {

class Discovery::Search {
public:
    struct Link {
        QUdpSocket socket;
        QHostAddress multicast;
        uint index;
        MdnsBrowse browse;
        Link(bool scanners, uint interfaceIndex) : index(interfaceIndex), browse(scanners, quint16(QRandomGenerator::global()->bounded(1, 65536))) {}
        void send() { for (const auto &packet : browse.questions()) socket.writeDatagram(packet, multicast, 5353); }
    };
    std::vector<std::unique_ptr<Link>> links;
};

Discovery::Discovery(QObject *parent) : QObject(parent)
{
    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, [this] {
        QSet<QUrl> seen;
        for (const auto &link : search_->links) {
            for (const auto &device : link->browse.devices(link->index)) {
                if (seen.contains(device.url)) continue;
                seen.insert(device.url);
                emit deviceFound(device.name, device.url, kind_ == Kind::Scanners);
            }
        }
        const bool available = !search_->links.empty();
        search_.reset();
        emit finished(available);
    });
}

Discovery::~Discovery() = default;

void Discovery::start(Kind kind)
{
    if (active()) return;
    kind_ = kind;
    search_ = std::make_unique<Search>();
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::CanMulticast) || (flags & QNetworkInterface::IsLoopBack)) continue;
        QSet<QAbstractSocket::NetworkLayerProtocol> activeProtocols;
        for (const auto &entry : iface.addressEntries()) {
            const auto ip = entry.ip();
            if (ip.isNull() || activeProtocols.contains(ip.protocol())) continue;
            auto link = std::make_unique<Search::Link>(kind == Kind::Scanners, iface.index());
            if (!link->socket.bind(ip, 0)) continue;
            link->socket.setMulticastInterface(iface);
            link->socket.setSocketOption(QAbstractSocket::MulticastTtlOption, 255);
            link->multicast = QHostAddress(ip.protocol() == QAbstractSocket::IPv6Protocol ? QStringLiteral("ff02::fb") : QStringLiteral("224.0.0.251"));
            if (ip.protocol() == QAbstractSocket::IPv6Protocol) link->multicast.setScopeId(QString::number(iface.index()));
            connect(&link->socket, &QUdpSocket::readyRead, this, [source = link.get()] {
                while (source->socket.hasPendingDatagrams()) {
                    const auto reply = source->socket.receiveDatagram(65535);
                    if (reply.senderPort() == 5353) source->browse.receive(reply.data());
                }
                source->send();
            });
            const auto initial = link->browse.questions();
            const auto sendBrowse = [source = link.get(), initial] {
                for (const auto &question : initial) source->socket.writeDatagram(question, source->multicast, 5353);
            };
            sendBrowse();
            QTimer::singleShot(1100, &link->socket, sendBrowse);
            activeProtocols.insert(ip.protocol());
            search_->links.push_back(std::move(link));
        }
    }
    timer_.start(search_->links.empty() ? 0 : 4200);
}

} // namespace pasiu
