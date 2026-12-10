#include "eeprom_fs.h"
#include <stddef.h>
#include <string.h>

#define EEPFS_MAGIC_LO 0x4DU // 'M'
#define EEPFS_MAGIC_HI 0x41U // 'A' -> "AM" (ArduMini)
#define EEPFS_VERSION  1U

#ifdef UNIT_TEST_HOST
static uint8_t sim_eeprom[EEPFS_TOTAL_SIZE];

void eepfs_host_reset_raw(uint8_t fill_byte) {
    memset(sim_eeprom, fill_byte, sizeof(sim_eeprom));
}

static uint8_t eep_read_u8(uint16_t addr) {
    return sim_eeprom[addr];
}

static void eep_update_u8(uint16_t addr, uint8_t val) {
    sim_eeprom[addr] = val;
}

static void eep_read_blk(void *dst, uint16_t addr, uint16_t len) {
    memcpy(dst, &sim_eeprom[addr], len);
}

static void eep_update_blk(const void *src, uint16_t addr, uint16_t len) {
    memcpy(&sim_eeprom[addr], src, len);
}
#else
#include <avr/eeprom.h>

static uint8_t eep_read_u8(uint16_t addr) {
    return eeprom_read_byte((const uint8_t *)(uintptr_t)addr);
}

static void eep_update_u8(uint16_t addr, uint8_t val) {
    eeprom_update_byte((uint8_t *)(uintptr_t)addr, val);
}

static void eep_read_blk(void *dst, uint16_t addr, uint16_t len) {
    eeprom_read_block(dst, (const void *)(uintptr_t)addr, len);
}

static void eep_update_blk(const void *src, uint16_t addr, uint16_t len) {
    eeprom_update_block(src, (void *)(uintptr_t)addr, len);
}
#endif

static uint16_t slot_addr(uint8_t slot) {
    return (uint16_t)(EEPFS_HEADER_SIZE + ((uint16_t)slot * (uint16_t)sizeof(eepfs_entry_t)));
}

static bool valid_name(const char *name) {
    if (name == NULL || name[0] == '\0') {
        return false;
    }
    uint8_t len = 0;
    while (name[len] != '\0') {
        if (len >= EEPFS_NAME_LEN) {
            return false;
        }
        len++;
    }
    return true;
}

static bool name_matches(const char *entry_name, const char *query) {
    if (entry_name[0] == '\0') {
        return false;
    }
    for (uint8_t i = 0; i < EEPFS_NAME_LEN; i++) {
        char ec = entry_name[i];
        char qc = query[i];
        if (ec != qc) {
            return false;
        }
        if (ec == '\0') {
            return true;
        }
    }
    // Both matched all 6 characters; query must end here
    return query[EEPFS_NAME_LEN] == '\0';
}

void eepfs_init(void) {
    uint8_t hdr[EEPFS_HEADER_SIZE];
    eep_read_blk(hdr, 0U, EEPFS_HEADER_SIZE);
    if (hdr[0] != EEPFS_MAGIC_LO || hdr[1] != EEPFS_MAGIC_HI || hdr[2] != EEPFS_VERSION) {
        eepfs_format();
    }
}

void eepfs_format(void) {
    uint8_t hdr[EEPFS_HEADER_SIZE] = { EEPFS_MAGIC_LO, EEPFS_MAGIC_HI, EEPFS_VERSION, 0U };
    eep_update_blk(hdr, 0U, EEPFS_HEADER_SIZE);

    eepfs_entry_t empty;
    memset(&empty, 0, sizeof(empty));
    for (uint8_t s = 0; s < EEPFS_MAX_FILES; s++) {
        eep_update_blk(&empty, slot_addr(s), sizeof(empty));
    }
}

bool eepfs_read_slot(uint8_t slot, eepfs_entry_t *entry) {
    if (slot >= EEPFS_MAX_FILES || entry == NULL) {
        return false;
    }
    eep_read_blk(entry, slot_addr(slot), sizeof(*entry));
    return entry->name[0] != '\0';
}

bool eepfs_find(const char *name, uint8_t *slot_out, eepfs_entry_t *entry_out) {
    if (!valid_name(name)) {
        return false;
    }
    eepfs_entry_t entry;
    for (uint8_t s = 0; s < EEPFS_MAX_FILES; s++) {
        if (eepfs_read_slot(s, &entry) && name_matches(entry.name, name)) {
            if (slot_out) {
                *slot_out = s;
            }
            if (entry_out) {
                *entry_out = entry;
            }
            return true;
        }
    }
    return false;
}

uint16_t eepfs_used_bytes(void) {
    uint16_t max_end = 0;
    eepfs_entry_t entry;
    for (uint8_t s = 0; s < EEPFS_MAX_FILES; s++) {
        if (eepfs_read_slot(s, &entry)) {
            uint16_t end = (uint16_t)(entry.offset + entry.length);
            if (end > max_end) {
                max_end = end;
            }
        }
    }
    return max_end;
}

uint16_t eepfs_free_bytes(void) {
    uint16_t used = eepfs_used_bytes();
    return (used >= EEPFS_DATA_SIZE) ? 0U : (uint16_t)(EEPFS_DATA_SIZE - used);
}

eepfs_status_t eepfs_write(const char *name, const uint8_t *data, uint16_t len) {
    if (!valid_name(name)) {
        return EEPFS_ERR_BAD_NAME;
    }
    if (len > EEPFS_DATA_SIZE) {
        return EEPFS_ERR_NO_SPACE;
    }

    // Check capacity accounting for potential overwrite of existing file
    eepfs_entry_t entry;
    uint16_t old_len = 0;
    bool exists = eepfs_find(name, NULL, &entry);
    if (exists) {
        old_len = entry.length;
    }

    uint16_t current_used = eepfs_used_bytes();
    if ((uint16_t)(current_used - old_len + len) > EEPFS_DATA_SIZE) {
        return EEPFS_ERR_NO_SPACE;
    }

    if (exists) {
        eepfs_rm(name);
    }

    // Find first free FAT slot
    int8_t free_slot = -1;
    for (uint8_t s = 0; s < EEPFS_MAX_FILES; s++) {
        if (!eepfs_read_slot(s, &entry)) {
            free_slot = (int8_t)s;
            break;
        }
    }
    if (free_slot < 0) {
        return EEPFS_ERR_NO_SLOT;
    }

    uint16_t write_offset = eepfs_used_bytes();
    if ((uint16_t)(write_offset + len) > EEPFS_DATA_SIZE) {
        return EEPFS_ERR_NO_SPACE;
    }

    if (len > 0 && data != NULL) {
        eep_update_blk(data, (uint16_t)(EEPFS_DATA_START + write_offset), len);
    }

    memset(&entry, 0, sizeof(entry));
    for (uint8_t i = 0; i < EEPFS_NAME_LEN && name[i] != '\0'; i++) {
        entry.name[i] = name[i];
    }
    entry.offset = write_offset;
    entry.length = len;
    eep_update_blk(&entry, slot_addr((uint8_t)free_slot), sizeof(entry));

    return EEPFS_OK;
}

uint16_t eepfs_read_chunk(const eepfs_entry_t *entry, uint16_t pos, uint8_t *buf, uint16_t len) {
    if (entry == NULL || buf == NULL || pos >= entry->length || len == 0) {
        return 0;
    }
    uint16_t avail = (uint16_t)(entry->length - pos);
    if (len > avail) {
        len = avail;
    }
    eep_read_blk(buf, (uint16_t)(EEPFS_DATA_START + entry->offset + pos), len);
    return len;
}

eepfs_status_t eepfs_rm(const char *name) {
    uint8_t slot = 0;
    eepfs_entry_t entry;
    if (!eepfs_find(name, &slot, &entry)) {
        return EEPFS_ERR_NOT_FOUND;
    }

    uint16_t total_used = eepfs_used_bytes();
    uint16_t del_off = entry.offset;
    uint16_t del_len = entry.length;

    // Clear FAT slot
    memset(&entry, 0, sizeof(entry));
    eep_update_blk(&entry, slot_addr(slot), sizeof(entry));

    // Compact trailing data bytes to eliminate external fragmentation
    if (del_len > 0 && (uint16_t)(del_off + del_len) <= total_used) {
        for (uint16_t p = (uint16_t)(del_off + del_len); p < total_used; p++) {
            uint8_t b = eep_read_u8((uint16_t)(EEPFS_DATA_START + p));
            eep_update_u8((uint16_t)(EEPFS_DATA_START + p - del_len), b);
        }

        for (uint8_t s = 0; s < EEPFS_MAX_FILES; s++) {
            if (eepfs_read_slot(s, &entry) && entry.offset > del_off) {
                entry.offset = (uint16_t)(entry.offset - del_len);
                eep_update_blk(&entry, slot_addr(s), sizeof(entry));
            }
        }
    }

    return EEPFS_OK;
}
