#include "mdns.hpp"
#include "directprint.hpp"
#include <QtEndian>

namespace pasiu {
namespace {

constexpr quint16 A = 1, Ptr = 12, Txt = 16, Aaaa = 28, Srv = 33;

QByteArray wireName(const QByteArray &labels)
{
    QByteArray name;
    for (const auto &label : labels.split('.')) {
        name += char(label.size());
        name += label;
    }
    return name + '\0';
}

QString displayHost(const QByteArray &name)
{
    QStringList labels;
    for (int i = 0; i < name.size() && name.at(i);) {
        const int length = uchar(name.at(i++));
        labels.append(QString::fromUtf8(name.constData() + i, length));
        i += length;
    }
    return labels.join(u'.');
}

bool readName(const QByteArray &packet, int &offset, QByteArray &name)
{
    int pos = offset;
    bool jumped = false;
    name.clear();
    for (int steps = 0; steps < 128 && pos < packet.size(); ++steps) {
        const int length = uchar(packet.at(pos++));
        if ((length & 0xc0) == 0xc0) {
            if (pos >= packet.size()) return false;
            const int target = ((length & 63) << 8) | uchar(packet.at(pos++));
            if (target >= pos - 2) return false;
            if (!jumped) offset = pos;
            jumped = true;
            pos = target;
        } else {
            if (length > 63 || pos + length > packet.size() || name.size() + length + 1 > 255) return false;
            name += char(length);
            name.append(packet.constData() + pos, length);
            pos += length;
            if (!length) {
                if (!jumped) offset = pos;
                return true;
            }
        }
    }
    return false;
}

struct Record { QByteArray name; quint16 type; int start; int end; quint32 ttl; };

} // namespace

MdnsBrowse::MdnsBrowse(bool scanners, quint16 transaction) : transaction_(transaction)
{
    const QList<QByteArray> types = scanners ? QList<QByteArray>{"_uscan", "_uscans"}
        : QList<QByteArray>{"_ipp", "_ipps", "_printer", "_pdl-datastream"};
    for (const auto &type : types) types_.append(wireName(type + "._tcp.local"));
}

QList<QByteArray> MdnsBrowse::questions()
{
    QList<QByteArray> result;
    const auto ask = [&](const QByteArray &name, quint16 type) {
        QByteArray packet(12, '\0');
        qToBigEndian(transaction_, packet.data());
        packet[5] = 1;
        packet += name;
        packet += char(type >> 8);
        packet += char(type);
        packet.append("\0\1", 2);
        if (requested_.size() < 1024 && !requested_.contains(packet)) {
            requested_.insert(packet);
            result.append(packet);
        }
    };
    for (const auto &type : types_) ask(type, Ptr);
    for (auto it = services_.cbegin(); it != services_.cend(); ++it) {
        if (!it->port) ask(it.key(), Srv);
        if (!it->hasTxt) ask(it.key(), Txt);
        if (!it->host.isEmpty() && !hosts_.contains(it->host)) {
            ask(it->host, A);
            ask(it->host, Aaaa);
        }
    }
    return result;
}

void MdnsBrowse::receive(const QByteArray &packet)
{
    if (packet.size() < 12 || packet.size() > 65535) return;
    const auto word = [&](int i) { return qFromBigEndian<quint16>(packet.constData() + i); };
    if ((word(0) && word(0) != transaction_) || (word(2) & 0xf80f) != 0x8000) return;
    const int questions = word(4), count = word(6) + word(8) + word(10);
    if (questions > 64 || count > 256) return;
    int pos = 12;
    QByteArray name;
    for (int i = 0; i < questions; ++i) {
        if (!readName(packet, pos, name) || pos + 4 > packet.size()) return;
        pos += 4;
    }
    QList<Record> records;
    for (int i = 0; i < count; ++i) {
        if (!readName(packet, pos, name) || pos + 10 > packet.size()) return;
        const int end = pos + 10 + word(pos + 8);
        if (end > packet.size()) return;
        if ((word(pos + 2) & 0x7fff) == 1) {
            records.append({name.toLower(), word(pos), pos + 10, end, qFromBigEndian<quint32>(packet.constData() + pos + 4)});
        }
        pos = end;
    }
    for (const auto &record : records) {
        if (record.type != Ptr || !types_.contains(record.name)) continue;
        int offset = record.start;
        if (!readName(packet, offset, name) || offset != record.end || name.isEmpty()) continue;
        const int length = uchar(name[0]);
        const auto key = name.toLower();
        if (!length || key.mid(1 + length) != record.name) continue;
        if (!record.ttl) services_.remove(key);
        else if (!services_.contains(key) && services_.size() < 128) {
            Service service;
            service.name = QString::fromUtf8(name.constData() + 1, length);
            service.type = record.name;
            services_.insert(key, service);
        }
    }
    for (const auto &record : records) {
        if (!record.ttl) continue;
        auto service = services_.find(record.name);
        if (service != services_.end() && record.type == Srv && record.end - record.start >= 7) {
            int offset = record.start + 6;
            if (readName(packet, offset, name) && offset == record.end) {
                service->host = name.toLower();
                service->port = word(record.start + 4);
            }
        } else if (service != services_.end() && record.type == Txt) {
            const QByteArray prefix = service->type.contains("_uscan") ? "rs=" : "rp=";
            for (int offset = record.start; offset < record.end;) {
                const int size = uchar(packet.at(offset++));
                if (offset + size > record.end) break;
                const QByteArray value = packet.mid(offset, size);
                if (value.toLower().startsWith(prefix)) service->path = QString::fromUtf8(value.mid(prefix.size()));
                offset += size;
            }
            service->hasTxt = true;
        } else if (hosts_.size() < 256 && record.type == A && record.end - record.start == 4) {
            hosts_[record.name] = QHostAddress(qFromBigEndian<quint32>(packet.constData() + record.start));
        } else if (hosts_.size() < 256 && record.type == Aaaa && record.end - record.start == 16 && !hosts_.contains(record.name)) {
            hosts_[record.name] = QHostAddress(reinterpret_cast<const quint8 *>(packet.constData() + record.start));
        }
    }
}

QList<MdnsDevice> MdnsBrowse::devices(uint interfaceIndex) const
{
    QList<MdnsDevice> found;
    for (const auto &service : services_) {
        const bool scan = service.type.contains("_uscan");
        const bool secure = service.type.contains("_ipps") || service.type.contains("_uscans");
        const bool raw = service.type.contains("_pdl-datastream"), lpd = service.type.contains("_printer");
        if (!service.port || service.host.size() < 2) continue;
        QString host = displayHost(service.host);
        auto address = hosts_.value(service.host);
        if (!secure && !address.isNull()) {
            if (address.isLinkLocal() && address.protocol() == QAbstractSocket::IPv6Protocol) address.setScopeId(QString::number(interfaceIndex));
            host = address.toString();
        }
        QUrl uri;
        uri.setScheme(raw ? QStringLiteral("socket") : lpd ? QStringLiteral("lpd") : scan ?
            (secure ? QStringLiteral("https") : QStringLiteral("http")) : (secure ? QStringLiteral("ipps") : QStringLiteral("ipp")));
        uri.setHost(host);
        uri.setPort(service.port);
        if (!raw) {
            QString path = service.path;
            if (path.isEmpty()) path = scan ? QStringLiteral("/eSCL") : lpd ? QString() : QStringLiteral("/ipp/print");
            if (!path.startsWith(u'/')) path.prepend(u'/');
            uri.setPath(path);
        }
        if (uri.isValid() && !uri.host().isEmpty() && (scan || !printerAddress(uri.toString(QUrl::FullyEncoded)).isEmpty())) {
            found.append({service.name, uri});
        }
    }
    return found;
}

} // namespace pasiu
