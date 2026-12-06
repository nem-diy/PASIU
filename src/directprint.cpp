#include "directprint.hpp"
#include "language.hpp"
#include "usb.hpp"

#include <QDeadlineTimer>
#include <QFileInfo>
#include <QHostAddress>
#include <QNetworkProxy>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTcpSocket>
#include <QTemporaryFile>
#include <cerrno>
#include <cstring>
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
#include "nativeprinter.hpp"
#else
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>
#endif

namespace pasiu {
namespace {

constexpr int SocketTimeout = 15'000;

bool writeSocket(QTcpSocket &socket, QByteArrayView bytes)
{
    if (socket.write(bytes.data(), bytes.size()) != bytes.size()) {
        return false;
    }
    while (socket.bytesToWrite() > 0) {
        if (!socket.waitForBytesWritten(SocketTimeout)) {
            return false;
        }
    }
    return true;
}

bool sendFile(QTcpSocket &socket, QIODevice &file)
{
    char buffer[64 * 1024];
    while (!file.atEnd()) {
        const qint64 size = file.read(buffer, sizeof buffer);
        if (size <= 0 || !writeSocket(socket, QByteArrayView(buffer, size))) {
            return false;
        }
    }
    return true;
}

bool acknowledged(QTcpSocket &socket)
{
    if (socket.bytesAvailable() == 0 && !socket.waitForReadyRead(SocketTimeout)) {
        return false;
    }
    char status = 0;
    return socket.getChar(&status) && status == '\0';
}

bool startLpdFile(QTcpSocket &socket, char command, qint64 size, const QByteArray &name)
{
    const QByteArray header = command + QByteArray::number(size) + ' ' + name + '\n';
    return writeSocket(socket, header) && acknowledged(socket);
}

QString sendLpd(QTcpSocket &socket, const QByteArray &queue, DirectFormat format, QIODevice &document)
{
    if (!writeSocket(socket, '\x02' + queue + '\n') || !acknowledged(socket)) {
        return text("The LPD server did not accept queue %1.").arg(QString::fromLatin1(queue));
    }
    const auto jobId = QRandomGenerator::global()->bounded(1000);
    const QByteArray identifier = QByteArray::number(jobId).rightJustified(3, '0') + "pasiu";
    const QByteArray controlName = "cfA" + identifier;
    const QByteArray documentName = "dfA" + identifier;
    const QByteArray originalName = format == DirectFormat::Pdf ? "PASIU.pdf" : "PASIU.ps";
    const QByteArray control = "Hpasiu\nPpasiu\nJPASIU\nl" + documentName + "\nU" + documentName
        + "\nN" + originalName + '\n';
    const QByteArray terminator(1, '\0');
    if (!startLpdFile(socket, '\x02', control.size(), controlName)
        || !writeSocket(socket, control + terminator) || !acknowledged(socket)
        || !startLpdFile(socket, '\x03', document.size(), documentName)
        || !sendFile(socket, document) || !writeSocket(socket, terminator) || !acknowledged(socket)) {
        return text("No confirmation from the printer. Check its queue before retrying. %1")
            .arg(socket.errorString());
    }
    return {};
}

#ifdef Q_OS_LINUX
QString sendUsb(const QString &path, QIODevice &document)
{
    const int printerFd = ::open(QFile::encodeName(path).constData(), O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (printerFd < 0) {
        return text("Could not open USB printer %1. %2").arg(path, QString::fromLocal8Bit(std::strerror(errno)));
    }
    const auto closePrinter = qScopeGuard([printerFd] { ::close(printerFd); });
    QFile usbClass(QStringLiteral("/sys/class/usbmisc/%1/dev").arg(QFileInfo(path).fileName()));
    struct stat info {};
    if (::fstat(printerFd, &info) != 0 || !S_ISCHR(info.st_mode) || !usbClass.open(QIODevice::ReadOnly)
        || usbClass.read(64).trimmed() != QByteArray::number(major(info.st_rdev)) + ':'
            + QByteArray::number(minor(info.st_rdev))) {
        return text("The USB printer is no longer available.");
    }

    char buffer[64 * 1024];
    while (!document.atEnd()) {
        const qint64 size = document.read(buffer, sizeof buffer);
        if (size <= 0) {
            return document.errorString();
        }
        qint64 sent = 0;
        QDeadlineTimer deadline(SocketTimeout);
        while (sent < size) {
            pollfd state{printerFd, POLLOUT, 0};
            const int ready = deadline.hasExpired() ? 0 : ::poll(&state, 1, deadline.remainingTime());
            if (ready < 0 && errno == EINTR) {
                continue;
            }
            if (ready <= 0 || (state.revents & (POLLERR | POLLHUP | POLLNVAL))) {
                return text("No confirmation from the printer. Check its queue before retrying. %1").arg(path);
            }
            const auto written = ::write(printerFd, buffer + sent, size - sent);
            if (written < 0 && (errno == EAGAIN || errno == EINTR)) {
                continue;
            }
            if (written <= 0) {
                return text("The job could not be sent completely. Check the printer before retrying. %1")
                    .arg(QString::fromLocal8Bit(std::strerror(errno)));
            }
            sent += written;
            deadline.setRemainingTime(SocketTimeout);
        }
    }
    return {};
}
#endif

} // namespace

bool isDirectPrinter(const QUrl &uri)
{
    return uri.scheme() == QStringLiteral("socket") || uri.scheme() == QStringLiteral("lpd")
#ifdef Q_OS_LINUX
        || uri.scheme() == QStringLiteral("usblp")
#endif
        ;
}

QUrl printerAddress(const QString &text)
{
    const QString address = text.trimmed();
    QUrl uri(address.contains(QStringLiteral("://")) ? address : QStringLiteral("ipp://") + address,
             QUrl::StrictMode);
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    if (uri.scheme() == nativePrinterScheme()) {
        return nativePrinterName(uri).isEmpty() ? QUrl() : uri;
    }
#else
    if (uri.scheme() == QStringLiteral("usblp")) {
        return uri.isValid() && uri.host().isEmpty() && uri.userInfo().isEmpty() && uri.port() == -1
            && !uri.hasQuery() && !uri.hasFragment() && isUsbPrinterFile(uri.path()) ? uri : QUrl();
    }
#endif
    if (!uri.isValid() || uri.host().isEmpty() || !uri.userInfo().isEmpty() || uri.hasFragment()
        || uri.port() == 0 || uri.toEncoded().size() > 1023) {
        return {};
    }
    if (uri.scheme() == QStringLiteral("raw") || uri.scheme() == QStringLiteral("jetdirect")) {
        uri.setScheme(QStringLiteral("socket"));
    }
    if (isDirectPrinter(uri)) {
        if (uri.hasQuery()) {
            return {};
        }
        if (uri.scheme() == QStringLiteral("socket")) {
            if (!uri.path().isEmpty() && uri.path() != QStringLiteral("/")) {
                return {};
            }
            uri.setPath(QString());
        } else {
            static const QRegularExpression queue(QStringLiteral("\\A/[A-Za-z0-9_.-]{1,127}\\z"));
            if (!queue.match(uri.path()).hasMatch() || uri.path() == QStringLiteral("/.")
                || uri.path() == QStringLiteral("/..")) {
                return {};
            }
        }
    } else if (uri.scheme() == QStringLiteral("ipp") || uri.scheme() == QStringLiteral("ipps")) {
        if (uri.path().isEmpty() || uri.path() == QStringLiteral("/")) {
            uri.setPath(QStringLiteral("/ipp/print"));
        }
    } else {
        return {};
    }
    return uri;
}

QString sendDirectPrint(const QUrl &uri, DirectFormat format, const Layout &layout, const QImage &image)
{
    if (!isDirectPrinter(uri) || printerAddress(uri.toString(QUrl::FullyEncoded)).isEmpty()) {
        return text("The direct print address is invalid.");
    }
    QTemporaryFile document;
    if (!document.open()) {
        return document.errorString();
    }
    const QString error = format == DirectFormat::Pdf ? writePdf(document, layout, image)
                                                       : writePostScript(document, layout, image);
    if (!error.isEmpty()) {
        return error;
    }
    if (!document.flush() || !document.seek(0)) {
        return document.errorString();
    }
#ifdef Q_OS_LINUX
    if (uri.scheme() == QStringLiteral("usblp")) {
        return sendUsb(uri.path(), document);
    }
#endif

    const bool lpd = uri.scheme() == QStringLiteral("lpd");
    QTcpSocket socket;
    socket.setProxy(QNetworkProxy::NoProxy);
    if (lpd) {
        // some lpd servers require a reserved client port as specified in rfc 1179
        for (quint16 port = 721; port <= 731; ++port) {
            if (socket.bind(QHostAddress::Any, port, QAbstractSocket::DontShareAddress)) {
                break;
            }
        }
    }
    socket.connectToHost(uri.host(), uri.port(lpd ? 515 : 9100));
    if (!socket.waitForConnected(SocketTimeout)) {
        return socket.errorString();
    }
    if (lpd) {
        return sendLpd(socket, uri.path().mid(1).toLatin1(), format, document);
    }
    if (!sendFile(socket, document)) {
        return text("The job could not be sent completely. Check the printer before retrying. %1")
            .arg(socket.errorString());
    }
    socket.disconnectFromHost();
    return {};
}

} // namespace pasiu
