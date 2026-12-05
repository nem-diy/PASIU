#include "window.hpp"
#include "language.hpp"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>

#ifdef Q_OS_MACOS
#include <QFileOpenEvent>
#include <QTimer>
#include <utility>

class MacApplication final : public QApplication {
public:
    using QApplication::QApplication;
    pasiu::Window *editor = nullptr;
    QStringList pending;
    bool event(QEvent *event) override
    {
        if (event->type() != QEvent::FileOpen) return QApplication::event(event);
        const auto path = static_cast<QFileOpenEvent *>(event)->file();
        if (!path.isEmpty()) pending.append(path);
        if (editor) QTimer::singleShot(0, editor, [this] { openPending(); });
        return true;
    }
    void openPending()
    {
        if (editor && !pending.isEmpty()) editor->openImages(std::exchange(pending, {}));
    }
};
#endif

int main(int argc, char **argv)
{
#ifdef Q_OS_MACOS
    MacApplication app(argc, argv);
#else
    QApplication app(argc, argv);
#endif
    QApplication::setOrganizationName(QStringLiteral("Pasiu"));
    QApplication::setApplicationName(QStringLiteral("pasiu"));
    QApplication::setApplicationDisplayName(QStringLiteral("Pasiu"));
    QApplication::setApplicationVersion(QStringLiteral(PASIU_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("pasiu"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/assets/breeze-icons/printer.svg")));

    const QSettings settings;
    pasiu::Language language(settings.value(QStringLiteral("language")).toString() == QStringLiteral("pl"));
    QCommandLineParser arguments;
    arguments.setApplicationDescription(pasiu::text("Precise photo layouts for printing and scanning"));
    arguments.addHelpOption();
    arguments.addVersionOption();
    arguments.addPositionalArgument(QStringLiteral("image"), pasiu::text("Images to open."), QStringLiteral("[image…]"));
    arguments.process(app);

    pasiu::Window window(language);
#ifdef Q_OS_MACOS
    app.editor = &window;
    app.openPending();
#endif
    window.show();
    if (!arguments.positionalArguments().isEmpty()) {
        window.openImages(arguments.positionalArguments());
    }
    return app.exec();
}
