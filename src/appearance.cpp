#include "appearance.hpp"

#include <QDialogButtonBox>
#include <QPushButton>

namespace pasiu {

void styleDialogButtons(QDialogButtonBox &buttons, Theme theme)
{
    buttons.button(QDialogButtonBox::Ok)->setIcon(breezeIcon(theme, "dialog-ok"));
    buttons.button(QDialogButtonBox::Cancel)->setIcon(breezeIcon(theme, "dialog-cancel"));
}

QPalette breezePalette(Theme theme)
{
    const bool dark = theme == Theme::Dark;
    const QColor window = dark ? QColor(32, 35, 38) : QColor(239, 240, 241);
    const QColor button = dark ? QColor(41, 44, 48) : QColor(252, 252, 252);
    const QColor text = dark ? QColor(252, 252, 252) : QColor(35, 38, 41);
    const QColor muted = dark ? QColor(161, 169, 177) : QColor(112, 125, 138);
    const QColor highlight(61, 174, 233);

    QPalette palette(button, window);
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::Base, dark ? QColor(20, 22, 24) : QColor(255, 255, 255));
    palette.setColor(QPalette::AlternateBase, dark ? QColor(29, 31, 34) : QColor(247, 247, 247));
    palette.setColor(QPalette::ToolTipBase, dark ? button : QColor(247, 247, 247));
    palette.setColor(QPalette::ToolTipText, text);
    palette.setColor(QPalette::Link, dark ? QColor(29, 153, 243) : QColor(41, 128, 185));
    palette.setColor(QPalette::LinkVisited, QColor(155, 89, 182));
    palette.setColor(QPalette::PlaceholderText, muted);
    palette.setColor(QPalette::Highlight, highlight);
    palette.setColor(QPalette::HighlightedText, QColor(20, 22, 24));
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    palette.setColor(QPalette::Accent, highlight);
#endif
    for (const auto role : {QPalette::WindowText, QPalette::ButtonText, QPalette::Text}) {
        palette.setColor(QPalette::Disabled, role, muted);
    }
    return palette;
}

QIcon breezeIcon(Theme theme, const char *name)
{
    const QString variant = theme == Theme::Dark ? QStringLiteral("dark") : QStringLiteral("light");
    return QIcon(QStringLiteral(":/assets/breeze-icons/%1/%2.svg").arg(variant, QString::fromLatin1(name)));
}

} // namespace pasiu
