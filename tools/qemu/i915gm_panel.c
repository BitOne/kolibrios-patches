/*
 * Just enough of an Intel 915GM display engine to test a mode setting driver:
 * a flat panel without EDID, fed by one pipe and one plane set up by a BIOS.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "qemu/timer.h"
#include "qemu/module.h"
#include "hw/pci/pci_device.h"
#include "hw/qdev-properties.h"

#define TYPE_PANEL "i915gm-panel"
OBJECT_DECLARE_SIMPLE_TYPE(PanelState, PANEL)
#define R(s, a) ((s)->regs[(a) >> 2])

struct PanelState {
    PCIDevice dev;
    MemoryRegion mem;
    uint32_t plane, format, active;
    bool stuck;
    uint32_t regs[0x40000];
};

static uint64_t panel_read(void *opaque, hwaddr a, unsigned size)
{
    PanelState *s = opaque;
    uint32_t v = R(s, a), sh = (a & 3) * 8;
    int pipe = a >> 12 & 1;

    switch (a & ~3) {
    case 0x5108:
        v = 0x0400;
        break;
    case 0x70024: case 0x71024:
        v |= 2;
        break;
    case 0x70000: case 0x71000:
        v = (R(s, 0x70008 + pipe * 0x1000) >> 31) || (pipe && s->stuck)
            ? (qemu_clock_get_us(QEMU_CLOCK_VIRTUAL) / 32) % 525 : 0;
        break;
    }
    return v >> sh;
}

static void panel_write(void *opaque, hwaddr a, uint64_t val, unsigned size)
{
    PanelState *s = opaque;
    uint32_t sh = (a & 3) * 8;
    uint32_t mask = (size == 4 ? 0xffffffffu : (1u << size * 8) - 1) << sh;

    R(s, a) = (R(s, a) & ~mask) | ((uint32_t)val << sh & mask);
    if (a >= 0x60000) {
        fprintf(stderr, "panel: %05x = %08x\n", (uint32_t)a & ~3, R(s, a));
    }
}

static const MemoryRegionOps panel_ops = {
    .read = panel_read, .write = panel_write, .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
    .impl = { .min_access_size = 1, .max_access_size = 4 },
};

static void panel_realize(PCIDevice *dev, Error **errp)
{
    PanelState *s = PANEL(dev);
    uint32_t p = 0x70180 + s->plane * 0x1000;

    memory_region_init_io(&s->mem, OBJECT(dev), &panel_ops, s, "i915gm-panel", 0x100000);
    pci_register_bar(dev, 0, PCI_BASE_ADDRESS_SPACE_MEMORY, &s->mem);
    R(s, 0x61180) = 0xc0000300;
    R(s, 0x61000) = 1055 << 16 | (s->active - 1);
    R(s, 0x6100c) = 524 << 16 | 479;
    R(s, 0x6101c) = 639 << 16 | 479;
    R(s, 0x61230) = 0x80000000;
    R(s, 0x71008) = 0x80000000;
    if (s->format) {
        R(s, p) = 0x81000000 | s->format << 26;
        R(s, p + 4) = 0x20000;
        R(s, p + 8) = 640 * 4;
        R(s, p + 16) = 479 << 16 | 639;
    }
}

static const Property panel_props[] = {
    DEFINE_PROP_UINT32("plane", PanelState, plane, 0),
    DEFINE_PROP_UINT32("format", PanelState, format, 6),
    DEFINE_PROP_UINT32("active", PanelState, active, 800),
    DEFINE_PROP_BOOL("stuck", PanelState, stuck, false),
};

static void panel_class_init(ObjectClass *klass, const void *data)
{
    PCIDeviceClass *k = PCI_DEVICE_CLASS(klass);

    k->realize = panel_realize;
    k->vendor_id = 0x8086;
    k->device_id = 0x2592;
    k->class_id = PCI_CLASS_DISPLAY_OTHER;
    device_class_set_props(DEVICE_CLASS(klass), panel_props);
}

static const TypeInfo panel_info = {
    .name = TYPE_PANEL, .parent = TYPE_PCI_DEVICE, .instance_size = sizeof(PanelState),
    .class_init = panel_class_init,
    .interfaces = (const InterfaceInfo[]) { { INTERFACE_CONVENTIONAL_PCI_DEVICE }, { } },
};

static void panel_register(void)
{
    type_register_static(&panel_info);
}
type_init(panel_register)
