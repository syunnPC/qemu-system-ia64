/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Common validation and state for HP IA-64 machines.
 */

#include "qemu/osdep.h"

#include "hw/ia64/hp_ia64.h"
#include "qemu/bswap.h"
#include "qemu/cutils.h"
#include "qemu/error-report.h"
#include "qemu/units.h"
#include "system/system.h"

#define HP_IA64_DESCRIPTOR_CHILD "platform-descriptor"

G_STATIC_ASSERT(sizeof(IA64HPIdentity) == 88);
G_STATIC_ASSERT(IA64_HP_IDENTITY_OFFSET + sizeof(IA64HPIdentity) <=
                IA64_HP_NVRAM_SIZE);

static bool hp_ia64_serial_valid(const char *serial)
{
    size_t i;

    if (!serial[0]) {
        return false;
    }
    for (i = 0; serial[i]; i++) {
        if (!g_ascii_isprint(serial[i])) {
            return false;
        }
    }
    return i < IA64_HP_SERIAL_SIZE;
}

static char *hp_ia64_get_serial(Object *obj, Error **errp)
{
    return g_strdup(HP_IA64_MACHINE(obj)->system_serial);
}

static void hp_ia64_set_serial(Object *obj, const char *value, Error **errp)
{
    HPIA64MachineState *s = HP_IA64_MACHINE(obj);

    if (s->firmware_args_valid) {
        error_setg(errp, "system-serial is fixed after initialization");
        return;
    }
    if (!hp_ia64_serial_valid(value)) {
        error_setg(errp, "system-serial must be 1 to %u printable ASCII bytes",
                   IA64_HP_SERIAL_SIZE - 1);
        return;
    }
    pstrcpy(s->system_serial, sizeof(s->system_serial), value);
}

static bool hp_ia64_identity_valid(const IA64HPIdentity *id)
{
    return le64_to_cpu(id->Magic) == IA64_HP_IDENTITY_MAGIC &&
           !id->Serial[sizeof(id->Serial) - 1] &&
           hp_ia64_serial_valid(id->Serial);
}

/* Keep QMP and QOM consistent with the identity in incoming guest state. */
void hp_ia64_nvram_post_load(HPIA64MachineState *machine, const uint8_t *data)
{
    IA64HPIdentity id;
    QemuUUID uuid;

    memcpy(&id, data + IA64_HP_IDENTITY_OFFSET, sizeof(id));
    if (hp_ia64_identity_valid(&id)) {
        memcpy(uuid.data, id.Uuid, sizeof(uuid.data));
        qemu_uuid = qemu_uuid_bswap(uuid);
        pstrcpy(machine->system_serial, sizeof(machine->system_serial),
                id.Serial);
    }
}

/*
 * Store the identity after the complete image, including any legacy bytes
 * behind the read-only firmware window. Only the live copy of that window
 * contains the effective identity, so it also follows the VM on migration.
 */
bool hp_ia64_nvram_load(HPIA64MachineState *machine, uint8_t *data,
                        char **pathp, Error **errp)
{
    const char *path = g_strcmp0(*pathp, "none") ? *pathp : NULL;
    g_autofree char *contents = NULL;
    g_autoptr(GError) error = NULL;
    gsize length = 0;
    IA64HPIdentity id = { 0 };
    QemuUUID uuid;
    bool fresh;

    if (path && !g_file_get_contents(path, &contents, &length, &error)) {
        if (!g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
            error_setg(errp, "cannot read HP NVRAM '%s': %s", path,
                       error->message);
            return false;
        }
        g_clear_error(&error);
    }
    fresh = length != IA64_HP_NVRAM_FILE_SIZE;
    if (!fresh) {
        memcpy(&id, contents + IA64_HP_NVRAM_SIZE, sizeof(id));
        if (!hp_ia64_identity_valid(&id)) {
            error_setg(errp, "invalid HP identity in NVRAM '%s'", path);
            return false;
        }
    } else if (length && length != IA64_PLATFORM_MIN_NVRAM_SIZE &&
               length != IA64_HP_NVRAM_SIZE) {
        error_setg(errp, "HP NVRAM '%s' must be empty, %zu, %u or %zu bytes, "
                   "found %zu", path, (size_t)IA64_PLATFORM_MIN_NVRAM_SIZE,
                   IA64_HP_NVRAM_SIZE, (size_t)IA64_HP_NVRAM_FILE_SIZE,
                   (size_t)length);
        return false;
    }
    memset(data, 0, IA64_HP_NVRAM_SIZE);
    if (length) {
        memcpy(data, contents, MIN(length, IA64_HP_NVRAM_SIZE));
    }

    if (!qemu_uuid_set) {
        if (fresh) {
            qemu_uuid_generate(&qemu_uuid);
        } else {
            memcpy(uuid.data, id.Uuid, sizeof(uuid.data));
            qemu_uuid = qemu_uuid_bswap(uuid);
        }
    }
    uuid = qemu_uuid_bswap(qemu_uuid);
    memcpy(id.Uuid, uuid.data, sizeof(id.Uuid));
    if (machine->system_serial[0]) {
        memset(id.Serial, 0, sizeof(id.Serial));
        pstrcpy(id.Serial, sizeof(id.Serial), machine->system_serial);
    } else {
        if (fresh) {
            snprintf(id.Serial, sizeof(id.Serial), "QEMU%016" PRIX64,
                     ldq_be_p(qemu_uuid.data + 8));
        }
        pstrcpy(machine->system_serial, sizeof(machine->system_serial),
                id.Serial);
    }
    id.Magic = cpu_to_le64(IA64_HP_IDENTITY_MAGIC);
    if (fresh && path) {
        contents = g_realloc(contents, IA64_HP_NVRAM_FILE_SIZE);
        memcpy(contents, data, IA64_HP_NVRAM_SIZE);
        memcpy(contents + IA64_HP_NVRAM_SIZE, &id, sizeof(id));
        if (!g_file_set_contents(path, contents, IA64_HP_NVRAM_FILE_SIZE,
                                 &error)) {
            g_autofree char *mode =
                object_property_get_str(OBJECT(machine), "nvram", &error_abort);

            if (strcmp(mode, "auto")) {
                error_setg(errp, "cannot save HP identity in NVRAM '%s': %s",
                           path, error->message);
                return false;
            }
            /* Installed firmware often lives in a read-only directory. */
            warn_report("using volatile HP NVRAM, cannot save '%s': %s",
                        path, error->message);
            g_clear_pointer(pathp, g_free);
        }
    }
    memcpy(data + IA64_HP_IDENTITY_OFFSET, &id, sizeof(id));
    return true;
}

void hp_ia64_nvram_commit(const char *path, const uint8_t *data, bool *warned)
{
    g_autofree char *contents = NULL;
    g_autoptr(GError) error = NULL;
    gsize length;
    const size_t end = IA64_HP_IDENTITY_OFFSET + sizeof(IA64HPIdentity);

    if (!g_file_get_contents(path, &contents, &length, &error)) {
        goto fail;
    }
    if (length != IA64_HP_NVRAM_FILE_SIZE ||
        ldq_le_p(contents + IA64_HP_NVRAM_SIZE) != IA64_HP_IDENTITY_MAGIC) {
        if (!*warned) {
            warn_report("refusing to overwrite changed HP NVRAM '%s'", path);
            *warned = true;
        }
        return;
    }
    /* Preserve both the bytes behind the window and the saved identity. */
    memcpy(contents, data, IA64_HP_IDENTITY_OFFSET);
    memcpy(contents + end, data + end, IA64_HP_NVRAM_SIZE - end);
    if (g_file_set_contents(path, contents, length, &error)) {
        return;
    }
fail:
    if (!*warned) {
        warn_report("cannot commit HP NVRAM '%s': %s", path, error->message);
        *warned = true;
    }
}

bool hp_ia64_machine_create_ras(HPIA64MachineState *machine, hwaddr base,
                                Error **errp)
{
    if (!machine) {
        error_setg(errp, "invalid HP IA-64 machine for RAS setup");
        return false;
    }
    if (machine->ras) {
        error_setg(errp, "HP IA-64 RAS hub is already installed");
        return false;
    }
    machine->ras = ia64_ras_hub_create(OBJECT(machine), "ras", base, errp);
    return machine->ras != NULL;
}

bool hp_ia64_machine_install_platform_descriptor(
    HPIA64MachineState *machine, const IA64PlatformDescriptor *header,
    const IA64PlatformDescriptorArrays *arrays, Error **errp)
{
    HPIA64MachineClass *hmc;
    MachineState *ms;
    IA64PlatformDescriptorDevice *device;
    IA64PlatformFirmwareArgs args;
    IA64PlatformDescriptor placed_header;
    uint32_t platform_id;

    if (machine == NULL || header == NULL || arrays == NULL) {
        error_setg(errp, "invalid HP IA-64 platform descriptor input");
        return false;
    }
    hmc = HP_IA64_MACHINE_GET_CLASS(machine);
    ms = MACHINE(machine);
    platform_id = le32_to_cpu(header->PlatformId);
    if (platform_id != hmc->platform_id) {
        error_setg(errp,
                   "HP IA-64 descriptor platform does not match the machine");
        return false;
    }
    if (le64_to_cpu(header->RamSize) != ms->ram_size ||
        le32_to_cpu(header->ProcessorCount) != ms->smp.cpus ||
        le32_to_cpu(header->SocketCount) != ms->smp.sockets ||
        le32_to_cpu(header->CoresPerSocket) != ms->smp.cores ||
        le32_to_cpu(header->ThreadsPerCore) != ms->smp.threads) {
        error_setg(errp,
                   "HP IA-64 descriptor RAM or CPU topology does not match "
                   "the machine");
        return false;
    }
    if (machine->descriptor_device != NULL || machine->firmware_args_valid) {
        error_setg(errp, "HP IA-64 platform descriptor is already installed");
        return false;
    }

    placed_header = *header;
    if (machine->firmware.base <
            hmc->descriptor_gpa + IA64_PLATFORM_DESC_MAX_SIZE &&
        hmc->descriptor_gpa <
            machine->firmware.base + ROUND_UP(machine->firmware.size, 0x2000)) {
        error_setg(errp, "firmware-base overlaps the platform descriptor");
        return false;
    }
    placed_header.FirmwareBase = cpu_to_le64(machine->firmware.base);
    placed_header.FirmwareSize = cpu_to_le64(machine->firmware.size);
    if (machine->firmware.legacy_raw) {
        placed_header.FormatRevision =
            cpu_to_le32(IA64_PLATFORM_DESC_FIXED_REVISION);
    }
    device = ia64_platform_desc_device_create(
        OBJECT(machine), HP_IA64_DESCRIPTOR_CHILD, hmc->descriptor_gpa,
        &placed_header, arrays, errp);
    if (device == NULL) {
        return false;
    }
    if (!ia64_platform_desc_device_get_firmware_args(device, &args) ||
        args.platform_id != hmc->platform_id) {
        ia64_platform_desc_device_destroy(device);
        error_setg(errp,
                   "HP IA-64 platform descriptor transport is unavailable");
        return false;
    }

    machine->firmware_args = args;
    machine->descriptor_low_ram_end = le64_to_cpu(header->LowRamEnd);
    machine->descriptor_device = device;
    machine->firmware_args_valid = true;
    return true;
}

bool hp_ia64_machine_apply_platform_firmware_args(
    const HPIA64MachineState *machine, IA64BootInfo *info)
{
    IA64PlatformFirmwareArgs installed_args;
    IA64BootInfo result;

    if (machine == NULL || info == NULL || !machine->firmware_args_valid ||
        machine->descriptor_device == NULL ||
        !ia64_platform_desc_device_get_firmware_args(machine->descriptor_device,
                                                     &installed_args) ||
        installed_args.descriptor_gpa !=
            machine->firmware_args.descriptor_gpa ||
        installed_args.descriptor_size !=
            machine->firmware_args.descriptor_size ||
        installed_args.firmware_compat_flags !=
            machine->firmware_args.firmware_compat_flags ||
        installed_args.platform_id != machine->firmware_args.platform_id ||
        info->low_ram_size != machine->descriptor_low_ram_end ||
        (!info->powered_off &&
         (machine->descriptor_low_ram_end < 16 ||
          info->stack_pointer != machine->descriptor_low_ram_end - 16))) {
        return false;
    }

    result = *info;
    ia64_machine_firmware_boot_info(&machine->firmware, &result);
    result.firmware_arg0 = installed_args.descriptor_gpa;
    result.firmware_arg1 = installed_args.descriptor_size;
    result.firmware_arg2 = installed_args.platform_id;
    result.firmware_args_valid = true;
    *info = result;
    return true;
}

bool hp_ia64_machine_validate(HPIA64MachineState *machine, Error **errp)
{
    HPIA64MachineClass *hmc = HP_IA64_MACHINE_GET_CLASS(machine);
    MachineState *ms = MACHINE(machine);

    if (ms->ram_size < hmc->minimum_ram_size) {
        g_autofree char *size = size_to_str(hmc->minimum_ram_size);

        error_setg(errp, "Invalid RAM size, should be at least %s", size);
        return false;
    }
    if (ms->ram_size > hmc->maximum_ram_size) {
        g_autofree char *size = size_to_str(hmc->maximum_ram_size);

        error_setg(errp, "Invalid RAM size, should be at most %s", size);
        return false;
    }
    if (hmc->validate_smp ? !hmc->validate_smp(ms, errp)
                          : !ia64_machine_validate_socket_smp(ms, 2, errp)) {
        return false;
    }
    return true;
}

static char *hp_ia64_machine_get_alat(Object *obj, Error **errp)
{
    HPIA64MachineState *s = HP_IA64_MACHINE(obj);
    MachineState *machine = MACHINE(obj);

    (void)errp;
    return g_strdup(ia64_machine_effective_alat_full(machine, s->alat_full)
                        ? "full"
                        : "zero");
}

static void hp_ia64_machine_set_alat(Object *obj, const char *value,
                                     Error **errp)
{
    HPIA64MachineState *s = HP_IA64_MACHINE(obj);

    if (g_str_equal(value, "zero")) {
        s->alat_full = false;
    } else if (g_str_equal(value, "full")) {
        s->alat_full = true;
    } else {
        error_setg(errp, "alat must be 'zero' or 'full'");
    }
}

static void hp_ia64_machine_instance_init(Object *obj)
{
    HPIA64MachineState *s = HP_IA64_MACHINE(obj);

    s->alat_full = false;
    ia64_machine_firmware_init(obj, &s->firmware);
}

static void hp_ia64_machine_instance_finalize(Object *obj)
{
    HPIA64MachineState *s = HP_IA64_MACHINE(obj);

    ia64_machine_cleanup_firmware_notifier(&s->firmware_notifier);
}

static void hp_ia64_machine_class_init(ObjectClass *oc, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);

    (void)data;
    mc->max_cpus = 2;
    mc->default_cpus = 1;
    mc->smp_props.prefer_sockets = true;
    mc->default_ram_size = 2 * GiB;
    mc->no_parallel = 1;
    mc->no_floppy = 1;
    object_class_property_add_str(oc, "system-serial", hp_ia64_get_serial,
                                  hp_ia64_set_serial);
    object_class_property_set_description(
        oc, "system-serial", "SMBIOS Type 1 system serial number");
    object_class_property_add_str(oc, "alat", hp_ia64_machine_get_alat,
                                  hp_ia64_machine_set_alat);
    object_class_property_set_description(
        oc, "alat", "Set the IA-64 ALAT model to 'zero' (default) or 'full'");
}

static const TypeInfo hp_ia64_machine_type = {
    .name = TYPE_HP_IA64_MACHINE,
    .parent = TYPE_MACHINE,
    .abstract = true,
    .instance_size = sizeof(HPIA64MachineState),
    .instance_init = hp_ia64_machine_instance_init,
    .instance_finalize = hp_ia64_machine_instance_finalize,
    .class_size = sizeof(HPIA64MachineClass),
    .class_init = hp_ia64_machine_class_init,
};

static void hp_ia64_machine_register_types(void)
{
    type_register_static(&hp_ia64_machine_type);
}

type_init(hp_ia64_machine_register_types)
