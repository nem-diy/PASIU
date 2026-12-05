#include "export.hpp"
#include "language.hpp"
#include "zip.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <cerrno>
#include <cstdio>
#include <system_error>
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace pasiu {
namespace {

QString destinationError(const QString &path, int code)
{
    switch (code) {
    case ENOENT: return text("The folder %1 does not exist. Choose an existing folder.").arg(path);
    case ENOTDIR: return text("The path %1 is not a folder. Choose a folder.").arg(path);
    case EACCES: case EPERM: return text("You do not have permission to save in %1. Choose a writable folder.").arg(path);
    case EROFS: return text("The destination %1 is read-only. Choose a writable folder.").arg(path);
    case EEXIST: case ENOTEMPTY: return text("%1 already exists. Choose another name.").arg(path);
    case ENOSPC:
#ifdef EDQUOT
    case EDQUOT:
#endif
        return text("There is not enough free space to save in %1.").arg(path);
    default: return text("Could not save to %1. %2").arg(path,
        QString::fromStdString(std::error_code(code, std::generic_category()).message()));
    }
}

#ifdef Q_OS_WIN
std::wstring windowsPath(const QString &path)
{
    const QString absolute = QDir::toNativeSeparators(QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
    const QString prefix = QStringLiteral(R"(\\?\)");
    if (absolute.startsWith(prefix)) {
        return absolute.toStdWString();
    }
    if (absolute.startsWith(QStringLiteral(R"(\\)"))) {
        return (prefix + QStringLiteral(R"(UNC\)") + absolute.mid(2)).toStdWString();
    }
    return (prefix + absolute).toStdWString();
}

QString windowsFileError(const QString &path, DWORD error)
{
    switch (error) {
    case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: return destinationError(path, ENOENT);
    case ERROR_DIRECTORY: return destinationError(path, ENOTDIR);
    case ERROR_SHARING_VIOLATION: case ERROR_ACCESS_DENIED: return destinationError(path, EACCES);
    case ERROR_ALREADY_EXISTS: case ERROR_FILE_EXISTS: return destinationError(path, EEXIST);
    case ERROR_WRITE_PROTECT: return destinationError(path, EROFS);
    case ERROR_DISK_FULL: case ERROR_HANDLE_DISK_FULL: return destinationError(path, ENOSPC);
    default: return text("Could not save to %1. %2").arg(path,
        QString::fromStdString(std::error_code(int(error), std::system_category()).message()));
    }
}
#endif

QString publish(const QString &source, const QString &target)
{
#ifdef Q_OS_WIN
    if (MoveFileExW(windowsPath(source).c_str(), windowsPath(target).c_str(), MOVEFILE_WRITE_THROUGH)) {
        return {};
    }
    const DWORD error = GetLastError();
    if (QFileInfo::exists(target)) {
        return destinationError(target, EEXIST);
    }
    const auto parent = QFileInfo(target).absolutePath();
    const auto problem = exportFolderError(parent);
    return problem.isEmpty() ? windowsFileError(target, error) : problem;
#else
    const QByteArray from = QFile::encodeName(source);
    const QByteArray to = QFile::encodeName(target);
#ifdef Q_OS_MACOS
    const int renamed = ::renamex_np(from.constData(), to.constData(), RENAME_EXCL);
#else
    const int renamed = ::renameat2(AT_FDCWD, from.constData(), AT_FDCWD, to.constData(), RENAME_NOREPLACE);
#endif
    if (renamed == 0) {
        return {};
    }
    const int code = errno;
    const QString parent = QFileInfo(target).absolutePath();
    if (const auto error = exportFolderError(parent); !error.isEmpty()) {
        return error;
    }
    if (code == ENOENT) {
        return text("The temporary export disappeared before it could be saved to %1. Try again.").arg(target);
    }
    return destinationError(code == EACCES || code == EROFS || code == EPERM ? parent : target, code);
#endif
}

QString extension(ExportFormat format)
{
    return format == ExportFormat::Pdf ? QStringLiteral(".pdf")
        : format == ExportFormat::Png ? QStringLiteral(".png") : QStringLiteral(".jpg");
}

QByteArray imageFormat(ExportFormat format)
{
    return format == ExportFormat::Png ? QByteArrayLiteral("png") : QByteArrayLiteral("jpeg");
}

QString writeExport(QIODevice &file, ExportFormat format, const Layout &layout, const QImage &image,
                    std::optional<QPoint> sheet = std::nullopt)
{
    const QPoint tile = sheet.value_or(QPoint());
    return format == ExportFormat::Pdf ? writePdf(file, layout, image, sheet)
        : writeImageSheet(file, layout, image, tile.x(), tile.y(), imageFormat(format));
}

QString sheetName(ExportFormat format, QSize grid, int column, int row)
{
    const int digits = QString::number(grid.width() * grid.height()).size();
    return QStringLiteral("%1%2").arg(row * grid.width() + column + 1, digits, 10, QLatin1Char('0')).arg(extension(format));
}

QString writeArchive(QIODevice &output, const QDir &parent, ExportFormat format, const Layout &layout,
                     const QImage &image)
{
    QTemporaryFile sheet(parent.filePath(QStringLiteral(".pasiu-sheet-XXXXXX")));
    if (!sheet.open()) {
        return sheet.errorString();
    }
    const QSize grid = layout.grid();
    ZipWriter zip(output);
    for (int row = 0; row < grid.height(); ++row) {
        for (int column = 0; column < grid.width(); ++column) {
            if (!sheet.resize(0) || !sheet.seek(0)) {
                return sheet.errorString();
            }
            if (const auto error = writeExport(sheet, format, layout, image, QPoint(column, row)); !error.isEmpty()) {
                return error;
            }
            if (!sheet.flush()) {
                return sheet.errorString();
            }
            const QByteArray name = sheetName(format, grid, column, row).toUtf8();
            if (const auto error = zip.add(name, sheet); !error.isEmpty()) {
                return error;
            }
        }
    }
    return zip.finish();
}

} // namespace

bool validExportName(const QString &name)
{
    if (name.isEmpty() || name == QStringLiteral(".") || name == QStringLiteral("..")
        || name.contains(u'/') || name.contains(QChar::Null)) return false;
#ifdef Q_OS_WIN
    if (name.endsWith(u' ') || name.endsWith(u'.')) return false;
    const QString forbidden = QStringLiteral(R"(\:*?"<>|)");
    for (const QChar ch : name) {
        if (ch.unicode() < 32 || forbidden.contains(ch)) return false;
    }
    const QString stem = name.section(u'.', 0, 0).trimmed().toUpper();
    if (stem == QStringLiteral("CON") || stem == QStringLiteral("PRN") || stem == QStringLiteral("AUX")
        || stem == QStringLiteral("NUL") || stem == QStringLiteral("CONIN$") || stem == QStringLiteral("CONOUT$")) return false;
    if (stem.size() == 4 && (stem.startsWith(QStringLiteral("COM")) || stem.startsWith(QStringLiteral("LPT")))
        && QStringLiteral("123456789¹²³").contains(stem.back())) return false;
#endif
    return true;
}

QString exportFolderError(const QString &folder)
{
    if (folder.isEmpty()) {
        return text("Choose an export folder.");
    }
#ifdef Q_OS_WIN
    const auto path = windowsPath(folder);
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        return windowsFileError(folder, GetLastError());
    }
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        return destinationError(folder, ENOTDIR);
    }
    const HANDLE directory = CreateFileW(path.c_str(), FILE_ADD_FILE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (directory == INVALID_HANDLE_VALUE) {
        return windowsFileError(folder, GetLastError());
    }
    CloseHandle(directory);
#else
    const QByteArray path = QFile::encodeName(folder);
    struct stat info{};
    if (::stat(path.constData(), &info) != 0) {
        return destinationError(folder, errno);
    }
    if (!S_ISDIR(info.st_mode)) {
        return destinationError(folder, ENOTDIR);
    }
    if (::faccessat(AT_FDCWD, path.constData(), W_OK | X_OK, AT_EACCESS) != 0) {
        return destinationError(folder, errno);
    }
#endif
    return {};
}

QString exportName(QString baseName, ExportFormat format, ExportMode mode)
{
    if (mode == ExportMode::SeparateFiles) {
        return baseName + QStringLiteral("-pages");
    }
    const QString suffix = mode == ExportMode::Zip ? QStringLiteral(".zip") : extension(format);
    if (!baseName.endsWith(suffix, Qt::CaseInsensitive)
        && !(mode == ExportMode::Document && format == ExportFormat::Jpeg
             && baseName.endsWith(QStringLiteral(".jpeg"), Qt::CaseInsensitive))) {
        baseName += suffix;
    }
    return baseName;
}

QString exportLayout(const QString &path, ExportFormat format, ExportMode mode, const Layout &layout,
                     const QImage &image, bool replaceFile)
{
    if (const QString error = layout.validate(image); !error.isEmpty()) {
        return error;
    }
    if (format != ExportFormat::Pdf && mode == ExportMode::Document && layout.grid() != QSize(1, 1)) {
        return text("Choose ZIP or separate files for a raster export with multiple sheets.");
    }
    const bool separateSheets = mode == ExportMode::SeparateFiles;
    QDir parent = QFileInfo(path).absoluteDir();
    if (const auto error = exportFolderError(parent.absolutePath()); !error.isEmpty()) {
        return error;
    }
    const QFileInfo target(path);
    if ((separateSheets || !replaceFile || !target.isFile()) && (target.exists() || target.isSymLink())) {
        return destinationError(path, EEXIST);
    }
    const auto writeFailure = [&](const QString &detail) {
        const QString problem = exportFolderError(parent.absolutePath());
        return problem.isEmpty() ? text("Could not save to %1. %2").arg(path, detail) : problem;
    };
    const auto write = [&](QIODevice &file) {
        return mode == ExportMode::Zip ? writeArchive(file, parent, format, layout, image)
                                       : writeExport(file, format, layout, image);
    };
    if (replaceFile && !separateSheets) {
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly)) {
            return writeFailure(file.errorString());
        }
        const QString error = write(file);
        if (!error.isEmpty()) {
            return writeFailure(error);
        }
        return file.commit() ? QString() : writeFailure(file.errorString());
    }

    QTemporaryDir staging(parent.filePath(QStringLiteral(".pasiu-export-XXXXXX")));
    if (!staging.isValid()) {
        return writeFailure(staging.errorString());
    }
    if (!separateSheets) {
        QFile file(staging.filePath(QStringLiteral("document")));
        if (!file.open(QIODevice::WriteOnly)) {
            return writeFailure(file.errorString());
        }
        const QString error = write(file);
        if (!error.isEmpty()) {
            return writeFailure(error);
        }
        if (!file.flush()) {
            return writeFailure(file.errorString());
        }
        file.close();
        return publish(file.fileName(), path);
    }

    const QSize grid = layout.grid();
    for (int row = 0; row < grid.height(); ++row) {
        for (int column = 0; column < grid.width(); ++column) {
            QFile file(staging.filePath(sheetName(format, grid, column, row)));
            if (!file.open(QIODevice::WriteOnly)) {
                return writeFailure(file.errorString());
            }
            if (const auto error = writeExport(file, format, layout, image, QPoint(column, row)); !error.isEmpty()) {
                return writeFailure(error);
            }
            if (!file.flush()) {
                return writeFailure(file.errorString());
            }
        }
    }
    if (const auto error = publish(staging.path(), path); !error.isEmpty()) {
        return error;
    }
    staging.setAutoRemove(false);
    return {};
}

} // namespace pasiu
