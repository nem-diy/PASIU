#pragma once

#include "layout.hpp"

namespace pasiu {

enum class ExportFormat { Pdf, Png, Jpeg };
enum class ExportMode { Document, SeparateFiles, Zip };

bool validExportName(const QString &name);
QString exportName(QString baseName, ExportFormat format, ExportMode mode);
QString exportFolderError(const QString &folder);
QString exportLayout(const QString &path, ExportFormat format, ExportMode mode, const Layout &layout,
                     const QImage &image, bool replaceFile);

} // namespace pasiu
