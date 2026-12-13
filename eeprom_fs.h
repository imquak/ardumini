#ifndef EEPROM_FS_H
#define EEPROM_FS_H

#include <stdint.h>
#include <stdbool.h>

#define EEPFS_TOTAL_SIZE 1024U
#define EEPFS_MAX_FILES  8U
#define EEPFS_NAME_LEN   6U

typedef struct {
    char name[EEPFS_NAME_LEN]; // 6-char max filename; name[0] == '\0' indicates free slot
    uint16_t offset;           // Offset in data region (bytes from EEPFS_DATA_START)
    uint16_t length;           // File size in bytes
    uint8_t crc8;              // CRC-8 checksum over file data bytes
    uint8_t flags;             // Reserved
} eepfs_entry_t;

_Static_assert(sizeof(eepfs_entry_t) == 12U, "eepfs_entry_t must be 12 bytes packed");

#define EEPFS_HEADER_SIZE 4U
#define EEPFS_DATA_START  (EEPFS_HEADER_SIZE + (EEPFS_MAX_FILES * (uint16_t)sizeof(eepfs_entry_t))) // 100 bytes
#define EEPFS_DATA_SIZE   (EEPFS_TOTAL_SIZE - EEPFS_DATA_START)                                     // 924 bytes

typedef enum {
    EEPFS_OK = 0,
    EEPFS_ERR_BAD_NAME = -1,
    EEPFS_ERR_NO_SLOT = -2,
    EEPFS_ERR_NO_SPACE = -3,
    EEPFS_ERR_NOT_FOUND = -4,
    EEPFS_ERR_EXISTS = -5
} eepfs_status_t;

void eepfs_init(void);
void eepfs_format(void);

bool eepfs_read_slot(uint8_t slot, eepfs_entry_t *entry);
bool eepfs_find(const char *name, uint8_t *slot_out, eepfs_entry_t *entry_out);
uint16_t eepfs_used_bytes(void);
uint16_t eepfs_free_bytes(void);

eepfs_status_t eepfs_write(const char *name, const uint8_t *data, uint16_t len);
eepfs_status_t eepfs_append(const char *name, const uint8_t *data, uint16_t len);
eepfs_status_t eepfs_mv(const char *old_name, const char *new_name);
uint16_t eepfs_read_chunk(const eepfs_entry_t *entry, uint16_t pos, uint8_t *buf, uint16_t len);
bool eepfs_verify_entry(const eepfs_entry_t *entry);
eepfs_status_t eepfs_rm(const char *name);

#endif // EEPROM_FS_H
