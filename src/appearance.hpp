#pragma once

#include <QIcon>
#include <QPalette>

class QDialogButtonBox;

namespace pasiu {

enum class Theme { Dark, Light };

void styleDialogButtons(QDialogButtonBox &buttons, Theme theme);
QPalette breezePalette(Theme theme);
QIcon breezeIcon(Theme theme, const char *name);

} // namespace pasiu
