/* SPDX-License-Identifier: GPL-2.0-or-later
 * Exercise actual ACPI/SMBIOS generation with only the fw_cfg sink stubbed. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define HV_ACPI_H
typedef struct HvFwCfg { int unused; } HvFwCfg;
static uint8_t *tables;
static uint32_t tables_len;
static uint8_t anchor[24];
int hv_fw_cfg_add_file(HvFwCfg *fw, const char *name, const void *data, uint32_t len) {
    (void)fw;
    if (!strcmp(name, "etc/smbios/smbios-tables")) {
        tables = malloc(len); assert(tables); memcpy(tables, data, len); tables_len = len;
    } else if (!strcmp(name, "etc/smbios/smbios-anchor")) {
        assert(len == sizeof(anchor)); memcpy(anchor, data, len);
    }
    return 0;
}
#include "../devices/acpi.c"
int main(void) {
    HvFwCfg fw = {0};
    hv_acpi_build_and_register(&fw, 8, 8ULL << 30, 32, 32);
    assert(tables && tables_len > 0 && !memcmp(anchor, "_SM3_", 5));
    unsigned sum = 0; for (size_t i = 0; i < sizeof(anchor); ++i) sum += anchor[i];
    assert((sum & 255) == 0);
    uint32_t advertised; memcpy(&advertised, anchor + 12, sizeof(advertised));
    assert(advertised == tables_len);
    size_t off = 0; int found = 0;
    for (int rec = 0; rec < 3; ++rec) {
        assert(off + 4 < tables_len);
        uint8_t type = tables[off], len = tables[off + 1];
        assert(len >= 4 && off + len < tables_len);
        size_t strings = off + len, end = strings;
        while (end + 1 < tables_len && (tables[end] || tables[end + 1])) ++end;
        assert(end + 1 < tables_len);
        if (type == 4) {
            assert(len == 42 && tables[off + 16] == 3);
            uint64_t id; memcpy(&id, tables + off + 8, sizeof(id));
            assert(id == 0x414fd0b1ULL); /* keep guest virtual CPU identity */
            for (int i = 18; i <= 23; ++i) assert(tables[off + i] == 0);
            assert(tables[off + 35] == 8 && tables[off + 36] == 8 && tables[off + 37] == 8);
            const char *s = (const char *)tables + strings;
            s += strlen(s) + 1; s += strlen(s) + 1;
            assert(strstr(s, "Lintel virtual CPU") && !strstr(s, "A20"));
            found = 1;
        }
        off = end + 2;
    }
    assert(found); free(tables);
    puts("SMBIOS layout and virtual CPU identity tests passed");
}
