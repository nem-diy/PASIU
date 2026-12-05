#include "scanpages.hpp"
#include "wia.hpp"
#include "language.hpp"

#include <QDir>
#include <QImageReader>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <windows.h>
#include <sti.h>
#include <wia.h>
#include <algorithm>

namespace pasiu {
namespace {

template<class T> struct ComPtr {
    T *value = nullptr;
    ComPtr() = default;
    ComPtr(const ComPtr &) = delete;
    ComPtr &operator=(const ComPtr &) = delete;
    ~ComPtr() { if (value) value->Release(); }
    T *operator->() const { return value; }
};

struct WiaSession {
    HRESULT apartment;
    HRESULT status;
    ComPtr<IWiaDevMgr2> manager;
    explicit WiaSession(DWORD mode) : apartment(CoInitializeEx(nullptr, mode)), status(apartment)
    {
        if (SUCCEEDED(apartment) || apartment == RPC_E_CHANGED_MODE) {
            status = CoCreateInstance(CLSID_WiaDevMgr2, nullptr, CLSCTX_LOCAL_SERVER,
                IID_IWiaDevMgr2, reinterpret_cast<void **>(&manager.value));
        }
    }
    ~WiaSession()
    {
        if (manager.value) {
            manager.value->Release();
            manager.value = nullptr;
        }
        if (SUCCEEDED(apartment)) CoUninitialize();
    }
};

struct WiaString {
    BSTR value;
    explicit WiaString(const QString &s) : value(SysAllocStringLen(reinterpret_cast<const OLECHAR *>(s.utf16()), s.size())) {}
    ~WiaString() { SysFreeString(value); }
    WiaString(const WiaString &) = delete;
    WiaString &operator=(const WiaString &) = delete;
};

QString wiaError(HRESULT status)
{
    wchar_t buffer[512]{};
    const DWORD length = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, DWORD(status), 0, buffer, 512, nullptr);
    return length ? QString::fromWCharArray(buffer, length).trimmed() : QStringLiteral("WIA 0x%1").arg(quint32(status), 8, 16, QLatin1Char('0'));
}

} // namespace

WiaDevices listWiaScanners()
{
    WiaSession session(COINIT_MULTITHREADED);
    ComPtr<IEnumWIA_DEV_INFO> devices;
    HRESULT result = session.status;
    if (SUCCEEDED(result)) result = session.manager->EnumDeviceInfo(WIA_DEVINFO_ENUM_LOCAL, &devices.value);
    if (FAILED(result)) return {{}, wiaError(result)};
    WiaDevices found;
    for (;;) {
        ComPtr<IWiaPropertyStorage> properties;
        ULONG returned = 0;
        result = devices->Next(1, &properties.value, &returned);
        if (FAILED(result)) return {{}, wiaError(result)};
        if (!returned) break;
        PROPSPEC keys[3]{};
        keys[0].propid = WIA_DIP_DEV_ID;
        keys[1].propid = WIA_DIP_DEV_TYPE;
        keys[2].propid = WIA_DIP_DEV_NAME;
        for (auto &key : keys) key.ulKind = PRSPEC_PROPID;
        PROPVARIANT values[3]{};
        const auto clear = qScopeGuard([&] { for (auto &value : values) PropVariantClear(&value); });
#ifdef __MINGW32__
        // mingw omits readmultiple but preserves its property storage slot
        auto *reader = reinterpret_cast<IPropertyStorage *>(properties.value);
#else
        auto *reader = properties.value;
#endif
        if (FAILED(reader->ReadMultiple(3, keys, values)) || values[0].vt != VT_BSTR
            || values[1].vt != VT_I4 || GET_STIDEVICE_TYPE(values[1].lVal) != StiDeviceTypeScanner) continue;
        const QString id = QString::fromWCharArray(values[0].bstrVal);
        if (!id.isEmpty()) {
            const QString name = values[2].vt == VT_BSTR ? QString::fromWCharArray(values[2].bstrVal) : QString();
            found.scanners.append({id, name.isEmpty() ? id : name});
        }
    }
    return found;
}

WiaScan acquireWiaImage(const QString &id, quintptr parentWindow)
{
    WiaSession session(COINIT_APARTMENTTHREADED);
    if (FAILED(session.status)) return {{}, wiaError(session.status)};
    QTemporaryDir directory;
    if (!directory.isValid()) return {{}, directory.errorString()};
    const WiaString device(id), folder(QDir::toNativeSeparators(directory.path())), file(QStringLiteral("scan"));
    if (!device.value || !folder.value || !file.value) return {{}, wiaError(E_OUTOFMEMORY)};
    LONG count = 0;
    BSTR *paths = nullptr;
    ComPtr<IWiaItem2> item;
    const HRESULT status = session.manager->GetImageDlg(WIA_DEVICE_DIALOG_USE_COMMON_UI, device.value,
        reinterpret_cast<HWND>(parentWindow), folder.value, file.value, &count, &paths, &item.value);
    const auto cleanup = qScopeGuard([&] {
        if (paths) {
            for (LONG index = 0; index < count; ++index) SysFreeString(paths[index]);
            CoTaskMemFree(paths);
        }
    });
    if (status == S_FALSE || status == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    if (FAILED(status)) return {{}, wiaError(status)};
    QStringList files;
    for (LONG index = 0; paths && index < count; ++index) {
        files.append(QString::fromWCharArray(paths[index]));
    }
    return readWiaPages(files);
}

WiaScan readWiaPages(const QStringList &paths)
{
    WiaScan scan;
    for (const auto &path : paths) {
        QImageReader reader(path);
        const auto error = appendScanPages(reader, scan.pages);
        if (!error.isEmpty()) return {{}, error};
    }
    return scan;
}

} // namespace pasiu
