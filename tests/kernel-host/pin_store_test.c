/* Boot PIN record loading against real AuroraFS over a disposable RAM disk. */
#include <stdio.h>
#include <string.h>
#include <blk.h>
#include <fs.h>
#include <pin_store.h>
#include <principal.h>

#define SECTORS 64u
static uint8_t disk[SECTORS * BLK_SECTOR];
static unsigned writes, fail_read_at;
static int read_error, read_only;

int blk_present(void) { return 1; }
uint64_t blk_sectors(void) { return SECTORS; }
int blk_readonly(void) { return read_only; }
int blk_error_definite(int rc) { (void)rc; return 1; }
int blk_flush(void) { return BLK_OK; }

int blk_read(uint64_t s, void *b, uint32_t n)
{
    if (read_error || (fail_read_at && writes >= fail_read_at)) return BLK_EIO;
    if (s >= SECTORS || n > SECTORS - s) return BLK_ERANGE;
    memcpy(b, disk + s * BLK_SECTOR, n * BLK_SECTOR);
    return BLK_OK;
}

int blk_write(uint64_t s, const void *b, uint32_t n)
{
    if (s >= SECTORS || n > SECTORS - s) return BLK_ERANGE;
    writes++;
    memcpy(disk + s * BLK_SECTOR, b, n * BLK_SECTOR);
    return BLK_OK;
}

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "pin_store: %s failed on line %d\n", #cond, __LINE__); return 1; } checks++; } while (0)

int main(void)
{
    unsigned checks = 0;
    struct pin_lock source, restored;
    static const uint8_t salt[PIN_SALT_LEN] = {1, 3, 5, 7};
    uint8_t record[PIN_REC_BYTES + 1] = {0};
    pin_init(&source);
    pin_init(&restored);
    CHECK(pin_set(&source, salt, "4062", 4) == PIN_OK);
    CHECK(pin_unlock(&source, 1, "4062", 4) == PIN_OK);
    CHECK(pin_export(&source, record) == PIN_OK);
    CHECK(pin_store_load(&restored, 0) == PIN_STORE_IO && restored.state == PIN_STATE_UNSET);
    CHECK(fs_format(SECTORS) == FS_OK && fs_mount() == FS_OK);
    CHECK(pin_store_load(&restored, 0) == PIN_STORE_ABSENT);

    fs_id_t foreign;
    CHECK(fs_create(601, PIN_STORE_NAME, FS_PERM_DEFAULT, &foreign) == FS_OK);
    CHECK(fs_write(601, foreign, 0, record, PIN_REC_BYTES) == PIN_REC_BYTES);
    CHECK(pin_store_load(&restored, 0) == PIN_STORE_ABSENT);

    fs_id_t owned;
    CHECK(fs_create(PRINCIPAL_SHELL, PIN_STORE_NAME, FS_PERM_DEFAULT, &owned) == FS_OK);
    CHECK(fs_write(PRINCIPAL_SHELL, owned, 0, record, PIN_REC_BYTES) == PIN_REC_BYTES);
    fs_unmount();
    read_only = 1;
    CHECK(fs_mount() == FS_OK);
    unsigned before = writes;
    CHECK(pin_store_load(&restored, 100) == PIN_STORE_OK && restored.state == PIN_STATE_LOCKED);
    CHECK(pin_unlock(&restored, 101, "4062", 4) == PIN_OK);
    CHECK(writes == before && fs_read(601, owned, 0, record, PIN_REC_BYTES) == FS_EBADID);
    struct pin_lock attempt = restored;
    CHECK(!pin_store_save_retry(&restored, &attempt) && writes == before);
    read_only = 0;

    CHECK(pin_lock_now(&attempt) == PIN_OK && pin_unlock(&attempt, 102, "9999", 4) == PIN_E_BAD_PIN);
    CHECK(pin_store_save_retry(&restored, &attempt));
    CHECK(!pin_store_save_retry(&restored, &attempt)); /* stale pre-attempt state */
    fs_unmount();
    CHECK(fs_mount() == FS_OK);
    CHECK(pin_store_load(&restored, 10) == PIN_STORE_OK && restored.failed_attempts == 1);
    attempt = restored;
    attempt.salt[0] ^= 1;
    before = writes;
    CHECK(!pin_store_save_retry(&restored, &attempt) && writes == before);

    attempt = restored;
    CHECK(pin_unlock(&attempt, 12, "4062", 4) == PIN_OK);
    fail_read_at = writes + 2; /* allow the data and inode commits, fail the verification read */
    CHECK(!pin_store_save_retry(&restored, &attempt));
    fail_read_at = 0;
    fs_unmount();
    CHECK(fs_mount() == FS_OK);
    CHECK(pin_store_load(&restored, 0) == PIN_STORE_OK && restored.failed_attempts == 0);
    CHECK(restored.state == PIN_STATE_LOCKED); /* unverified unlock never carries over */

    pin_init(&restored);
    read_error = 1;
    CHECK(pin_store_load(&restored, 100) == PIN_STORE_IO && restored.state == PIN_STATE_UNSET);
    read_error = 0;
    CHECK(fs_set_perm(PRINCIPAL_SHELL, owned, FS_PERM_DEFAULT | FS_PERM_OTHER_R) == FS_OK);
    CHECK(pin_store_load(&restored, 100) == PIN_STORE_INVALID && restored.state == PIN_STATE_UNSET);
    CHECK(fs_set_perm(PRINCIPAL_SHELL, owned, FS_PERM_DEFAULT) == FS_OK);
    record[20] ^= 1;
    CHECK(fs_write(PRINCIPAL_SHELL, owned, 0, record, PIN_REC_BYTES) == PIN_REC_BYTES);
    CHECK(pin_store_load(&restored, 100) == PIN_STORE_INVALID && restored.state == PIN_STATE_UNSET);
    record[20] ^= 1;
    CHECK(fs_write(PRINCIPAL_SHELL, owned, 0, record, sizeof record) == sizeof record);
    CHECK(pin_store_load(&restored, 100) == PIN_STORE_INVALID && restored.state == PIN_STATE_UNSET);
    printf("pin_store: %u passed, 0 failed\n", checks);
    return 0;
}
