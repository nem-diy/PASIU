#include "discovery.hpp"
#include "directprint.hpp"
#include "usb.hpp"

#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QHostAddress>
#include <net/if.h>

namespace pasiu {
namespace {

const QString Service = QStringLiteral("org.freedesktop.Avahi");
const QString Server = QStringLiteral("org.freedesktop.Avahi.Server");
const QString Server2 = QStringLiteral("org.freedesktop.Avahi.Server2");
const QString Browser = QStringLiteral("org.freedesktop.Avahi.ServiceBrowser");
const QString AddedSignal = QStringLiteral("ItemNew");

QUrl deviceUrl(const QVariantList &data, const QString &type, const QString &name)
{
    const bool scanner = type.startsWith(QStringLiteral("_uscan"));
    const bool secure = type == QStringLiteral("_ipps._tcp") || type == QStringLiteral("_uscans._tcp");
    const bool raw = type == QStringLiteral("_pdl-datastream._tcp");
    const bool lpd = type == QStringLiteral("_printer._tcp");
    QUrl url;
    url.setScheme(raw ? QStringLiteral("socket") : lpd ? QStringLiteral("lpd")
        : scanner ? (secure ? QStringLiteral("https") : QStringLiteral("http"))
                  : (secure ? QStringLiteral("ipps") : QStringLiteral("ipp")));
    QString host = data.at(5).toString();
    const auto records = qdbus_cast<QList<QByteArray>>(data.at(9));
    if (!secure || host.isEmpty()) {
        host = data.at(7).toString();
        const QHostAddress address(host);
        if (!secure && !raw && !lpd && isIppUsbAdvertisement(address, records, name)) {
            host = QStringLiteral("localhost");
        } else if (address.protocol() == QAbstractSocket::IPv6Protocol && address.isLinkLocal()) {
            char interfaceName[IF_NAMESIZE];
            if (data.at(0).toInt() > 0 && if_indextoname(data.at(0).toUInt(), interfaceName)) {
                host += u'%' + QString::fromLatin1(interfaceName);
            }
        }
    }
    url.setHost(host);
    const int port = data.at(8).toInt();
    if (!url.isValid() || url.host().isEmpty() || port < 1 || port > 65535) {
        return {};
    }
    url.setPort(port);
    if (raw) {
        return url;
    }

    const QByteArray key = scanner ? QByteArrayLiteral("rs=") : QByteArrayLiteral("rp=");
    QString path = scanner ? QStringLiteral("/eSCL") : lpd ? QString() : QStringLiteral("/ipp/print");
    for (const QByteArray &record : records) {
        if (record.startsWith(key) && record.size() > key.size()) {
            path = QString::fromUtf8(record.mid(key.size()));
            if (!path.startsWith(u'/')) {
                path.prepend(u'/');
            }
            break;
        }
    }
    url.setPath(path);
    return lpd ? printerAddress(url.toString(QUrl::FullyEncoded)) : url;
}

} // namespace

Discovery::Discovery(QObject *parent) : QObject(parent), bus_(QDBusConnection::systemBus())
{
    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, &Discovery::finish);
}

Discovery::~Discovery()
{
    for (const QString &path : std::as_const(browsers_)) {
        freeBrowser(path);
    }
}

void Discovery::start(Kind kind)
{
    if (active()) {
        return;
    }
    kind_ = kind;
    if (!bus_.isConnected()) {
        emit finished(false);
        return;
    }

    addresses_.clear();
    services_.clear();
    started_ = false;
    ++search_;
    const QStringList types = kind == Kind::Scanners
        ? QStringList{QStringLiteral("_uscan._tcp"), QStringLiteral("_uscans._tcp")}
        : QStringList{QStringLiteral("_ipp._tcp"), QStringLiteral("_ipps._tcp"),
                      QStringLiteral("_pdl-datastream._tcp"), QStringLiteral("_printer._tcp")};
    preparing_ = types.size();
    timer_.start(4500);
    for (const QString &type : types) {
        prepareBrowser(type, search_);
    }
}

void Discovery::prepareBrowser(const QString &type, quint64 search)
{
    auto request = QDBusMessage::createMethodCall(Service, QStringLiteral("/"), Server2,
                                                   QStringLiteral("ServiceBrowserPrepare"));
    request << -1 << -1 << type << QString() << uint(0);
    auto *watcher = new QDBusPendingCallWatcher(bus_.asyncCall(request, 2500), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, search] {
        const QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        watcher->deleteLater();
        if (!active() || search != search_) {
            if (!reply.isError()) {
                freeBrowser(reply.value().path());
            }
            return;
        }
        --preparing_;
        if (!reply.isError()) {
            const QString path = reply.value().path();
            const bool connected = bus_.connect(Service, path, Browser, AddedSignal, this,
                         SLOT(resolve(int,int,QString,QString,QString,uint)));
            if (connected) {
                browsers_.append(path);
                started_ = true;
                auto start = QDBusMessage::createMethodCall(Service, path, Browser, QStringLiteral("Start"));
                bus_.call(start, QDBus::NoBlock);
            } else {
                freeBrowser(path);
            }
        }
        if (preparing_ == 0 && !started_) {
            finish();
        }
    });
}

void Discovery::resolve(int interfaceIndex, int protocol, const QString &name,
                        const QString &type, const QString &domain, uint)
{
    if (!active() || services_.size() >= 128) {
        return;
    }
    const QString key = type + u'|' + domain + u'|' + name + u'|' + QString::number(protocol);
    if (services_.contains(key)) {
        return;
    }
    services_.insert(key);
    auto request = QDBusMessage::createMethodCall(Service, QStringLiteral("/"), Server,
                                                   QStringLiteral("ResolveService"));
    request << interfaceIndex << protocol << name << type << domain << protocol << uint(0);
    auto *watcher = new QDBusPendingCallWatcher(bus_.asyncCall(request, 2500), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, name, type, search = search_] {
        const auto reply = watcher->reply();
        watcher->deleteLater();
        if (!active() || search != search_ || reply.type() != QDBusMessage::ReplyMessage
            || reply.arguments().size() != 11) {
            return;
        }
        const QUrl url = deviceUrl(reply.arguments(), type, name);
        if (!url.isEmpty() && !addresses_.contains(url)) {
            addresses_.insert(url);
            emit deviceFound(name, url, type.startsWith(QStringLiteral("_uscan")));
        }
    });
}

void Discovery::freeBrowser(const QString &path)
{
    bus_.disconnect(Service, path, Browser, AddedSignal, this,
                    SLOT(resolve(int,int,QString,QString,QString,uint)));
    auto request = QDBusMessage::createMethodCall(Service, path, Browser, QStringLiteral("Free"));
    bus_.call(request, QDBus::NoBlock);
}

void Discovery::finish()
{
    timer_.stop();
    for (const QString &path : std::as_const(browsers_)) {
        freeBrowser(path);
    }
    browsers_.clear();
    emit finished(started_);
}

} // namespace pasiu
