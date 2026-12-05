#include "usb.hpp"

#include <QScopeGuard>
#include <windows.h>
#include <cfgmgr32.h>
#include <setupapi.h>
#include <initguid.h>
#include <devguid.h>
#include <usbprint.h>
#include <algorithm>

namespace pasiu {

QString windowsUsbPort(const QStringList &ancestors)
{
    QString interfaceId;
    for (const auto &ancestor : ancestors) {
        const QString name = ancestor.toUpper();
        if (name.startsWith(QStringLiteral("USB\\VID_"))) {
            if (!name.section(u'\\', 1, 1).contains(QStringLiteral("&MI_"))) {
                if (!interfaceId.isEmpty() && name.section(u'\\', 1, 1)
                    != interfaceId.section(u'\\', 1, 1).section(QStringLiteral("&MI_"), 0, 0)) return interfaceId;
                return name;
            }
            interfaceId = name;
        }
    }
    return interfaceId;
}

namespace {

QString usbParent(DEVINST node)
{
    QStringList ancestors;
    for (int depth = 0; depth < 24; ++depth) {
        wchar_t id[MAX_DEVICE_ID_LEN]{};
        if (CM_Get_Device_IDW(node, id, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS) break;
        ancestors.append(QString::fromWCharArray(id));
        DEVINST parent;
        if (CM_Get_Parent(&parent, node, 0) != CR_SUCCESS || parent == node) {
            break;
        }
        node = parent;
    }
    return windowsUsbPort(ancestors);
}

QString deviceName(HDEVINFO list, SP_DEVINFO_DATA &item)
{
    for (DWORD property : {DWORD(SPDRP_FRIENDLYNAME), DWORD(SPDRP_DEVICEDESC)}) {
        wchar_t value[512]{};
        if (SetupDiGetDeviceRegistryPropertyW(list, &item, property, nullptr,
                reinterpret_cast<BYTE *>(value), sizeof(value) - sizeof(wchar_t), nullptr)) {
            return QString::fromWCharArray(value);
        }
    }
    return {};
}

} // namespace

QList<UsbDevice> findUsbDevices()
{
    QList<UsbDevice> devices;
    const auto collect = [&](const GUID &kind, bool printer, DWORD flags) {
        const HDEVINFO list = SetupDiGetClassDevsW(&kind, nullptr, nullptr, DIGCF_PRESENT | flags);
        if (list == INVALID_HANDLE_VALUE) {
            return;
        }
        const auto release = qScopeGuard([&] { SetupDiDestroyDeviceInfoList(list); });
        SP_DEVINFO_DATA item{};
        item.cbSize = sizeof(item);
        for (DWORD index = 0; SetupDiEnumDeviceInfo(list, index, &item); ++index) {
            if (!printer) {
                const HKEY key = SetupDiOpenDevRegKey(list, &item, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_QUERY_VALUE);
                if (key != INVALID_HANDLE_VALUE) {
                    DWORD type = 0;
                    DWORD size = sizeof(type);
                    const auto read = RegGetValueW(key, nullptr, L"DeviceType", RRF_RT_REG_DWORD, nullptr, &type, &size);
                    RegCloseKey(key);
                    if (read == ERROR_SUCCESS && LOWORD(type) != 1) continue;
                }
            }
            const auto port = usbParent(item.DevInst);
            if (port.isEmpty()) {
                continue;
            }
            auto existing = std::find_if(devices.begin(), devices.end(), [&](const UsbDevice &value) { return value.port == port; });
            if (existing == devices.end()) {
                UsbDevice device;
                device.port = port;
                device.name = deviceName(list, item);
                if (device.name.isEmpty()) {
                    device.name = port;
                }
                devices.append(device);
                existing = devices.end() - 1;
            }
            existing->printer |= printer;
            existing->scanner |= !printer;
        }
    };
    collect(GUID_DEVCLASS_PRINTER, true, 0);
    collect(GUID_DEVCLASS_IMAGE, false, 0);
    collect(GUID_DEVINTERFACE_USBPRINT, true, DIGCF_DEVICEINTERFACE);
    return devices;
}

} // namespace pasiu
