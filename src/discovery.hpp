#pragma once

#include <QtGlobal>
#ifdef Q_OS_LINUX
#include <QDBusConnection>
#else
#include <memory>
#endif
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUrl>

namespace pasiu {

class Discovery final : public QObject
{
    Q_OBJECT
public:
    enum class Kind { Printers, Scanners };
    explicit Discovery(QObject *parent = nullptr);
    ~Discovery() override;
    void start(Kind kind);
    Kind kind() const { return kind_; }
    bool active() const { return timer_.isActive(); }

signals:
    void deviceFound(const QString &name, const QUrl &address, bool scanner);
    void finished(bool available);

#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
private:
    class Search;
    std::unique_ptr<Search> search_;
#else
private slots:
    void resolve(int interfaceIndex, int protocol, const QString &name,
                 const QString &type, const QString &domain, uint flags);

private:
    void prepareBrowser(const QString &type, quint64 search);
    void freeBrowser(const QString &path);
    void finish();

    QDBusConnection bus_;
    QStringList browsers_;
    QSet<QUrl> addresses_;
    QSet<QString> services_;
    quint64 search_ = 0;
    int preparing_ = 0;
    bool started_ = false;
#endif
    QTimer timer_;
    Kind kind_ = Kind::Printers;
};

} // namespace pasiu
