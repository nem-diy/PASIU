#include "usb.hpp"

#include <IOKit/IOKitLib.h>
#include <CoreFoundation/CFNumber.h>
#include <QScopeGuard>
#include <QSet>

namespace pasiu {

QList<UsbDevice> findUsbDevices()
{
    QList<UsbDevice> devices;
    io_iterator_t interfaces = 0;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOUSBHostInterface"), &interfaces) != KERN_SUCCESS) return devices;
    const auto release = qScopeGuard([&] { IOObjectRelease(interfaces); });
    QSet<uint64_t> seen;
    while (io_object_t interface = IOIteratorNext(interfaces)) {
        const auto releaseInterface = qScopeGuard([&] { IOObjectRelease(interface); });
        auto value = IORegistryEntryCreateCFProperty(interface, CFSTR("bInterfaceClass"), nullptr, 0);
        int type = 0;
        if (value) {
            if (CFGetTypeID(value) == CFNumberGetTypeID()) CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberIntType, &type);
            CFRelease(value);
        }
        if (type != 7) continue;
        io_registry_entry_t parent = 0;
        if (IORegistryEntryGetParentEntry(interface, kIOServicePlane, &parent) != KERN_SUCCESS) continue;
        const auto releaseParent = qScopeGuard([&] { IOObjectRelease(parent); });
        uint64_t id = 0;
        if (IORegistryEntryGetRegistryEntryID(parent, &id) != KERN_SUCCESS || seen.contains(id)) continue;
        io_name_t name{};
        if (IORegistryEntryGetName(parent, name) != KERN_SUCCESS) continue;
        seen.insert(id);
        UsbDevice printer;
        printer.name = QString::fromUtf8(name);
        printer.port = QString::number(id);
        printer.printer = true;
        devices.append(printer);
    }
    return devices;
}

} // namespace pasiu
