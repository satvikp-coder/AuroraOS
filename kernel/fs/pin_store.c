/* Boot loading and durable retry counting for the native shell PIN credential. */
#include <fs.h>
#include <pin_store.h>
#include <principal.h>

static int read_record(fs_id_t *id, uint8_t record[PIN_REC_BYTES])
{
    int rc = fs_lookup_owner(PRINCIPAL_SHELL, PIN_STORE_NAME, id);
    if (rc == FS_ENOENT) return PIN_STORE_ABSENT;
    if (rc != FS_OK) return PIN_STORE_IO;

    struct fs_stat st;
    if (fs_stat(0, *id, &st) != FS_OK) return PIN_STORE_IO;
    if (st.owner != PRINCIPAL_SHELL || st.perm != FS_PERM_DEFAULT || st.size != PIN_REC_BYTES)
        return PIN_STORE_INVALID;

    if (fs_read(PRINCIPAL_SHELL, *id, 0, record, PIN_REC_BYTES) != PIN_REC_BYTES)
        return PIN_STORE_IO;
    return PIN_STORE_OK;
}

int pin_store_load(struct pin_lock *pin, uint64_t now_ms)
{
    fs_id_t id;
    uint8_t record[PIN_REC_BYTES];
    int rc = read_record(&id, record);
    if (rc != PIN_STORE_OK) return rc;
    return pin_import(pin, record, now_ms) == PIN_OK ? PIN_STORE_OK : PIN_STORE_INVALID;
}

static int same_record(const uint8_t a[PIN_REC_BYTES], const uint8_t b[PIN_REC_BYTES])
{
    return sha256_equal(a, b) && sha256_equal(a + 32, b + 32) && sha256_equal(a + 64, b + 64);
}

int pin_store_save_retry(const struct pin_lock *prior, const struct pin_lock *next)
{
    fs_id_t id;
    uint8_t record[PIN_REC_BYTES], before[PIN_REC_BYTES], after[PIN_REC_BYTES];
    if (pin_export(prior, before) != PIN_OK || pin_export(next, after) != PIN_OK)
        return 0;
    /* Salt and digest identify the same enrolled credential. Only the counter changes. */
    if (!sha256_equal(before + 32, after + 32)) return 0;
    for (size_t i = 16; i < 32; i++)
        if (before[i] != after[i]) return 0;

    if (read_record(&id, record) != PIN_STORE_OK || !same_record(before, record)) return 0;

    return fs_write(PRINCIPAL_SHELL, id, 0, after, sizeof after) == (int)sizeof after &&
           fs_read(PRINCIPAL_SHELL, id, 0, record, sizeof record) == (int)sizeof record &&
           same_record(after, record);
}
