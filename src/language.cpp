#include "language.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QLibraryInfo>
#include <QLocale>
#include <cstring>

namespace pasiu {

QString text(const char *english)
{
    return QCoreApplication::translate("Pasiu", english);
}

PolishCatalog::PolishCatalog()
{
    QFile file(QStringLiteral(":/translations/pl.json"));
    if (file.open(QIODevice::ReadOnly)) {
        entries_ = QJsonDocument::fromJson(file.readAll()).object();
    }
}

QString PolishCatalog::translate(const char *context, const char *source, const char *, int) const
{
    return context && source && std::strcmp(context, "Pasiu") == 0
        ? entries_.value(QString::fromUtf8(source)).toString() : QString();
}

Language::Language(bool polish)
{
    setPolish(polish);
}

void Language::setPolish(bool polish)
{
    QLocale::setDefault(polish ? QLocale(QLocale::Polish, QLocale::Poland)
                               : QLocale(QLocale::English, QLocale::UnitedStates));
    if (polish_ == polish) {
        return;
    }
    polish_ = polish;
    if (polish) {
        if (qtBase_.isEmpty()) {
            const bool loaded = qtBase_.load(QStringLiteral(":/translations/qtbase_pl.qm"))
                || qtBase_.load(QStringLiteral("qtbase_pl"), QLibraryInfo::path(QLibraryInfo::TranslationsPath));
            Q_UNUSED(loaded);
        }
        if (!qtBase_.isEmpty()) {
            QCoreApplication::installTranslator(&qtBase_);
        }
        QCoreApplication::installTranslator(&catalog_);
    } else {
        QCoreApplication::removeTranslator(&catalog_);
        QCoreApplication::removeTranslator(&qtBase_);
    }
}

} // namespace pasiu
