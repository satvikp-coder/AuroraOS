/* Read-only boot loading of the native shell PIN credential. */
#include <fs.h>
#include <pin_store.h>
#include <principal.h>

int pin_store_load(struct pin_lock *pin, uint64_t now_ms)
{
    fs_id_t id;
    int rc = fs_lookup_owner(PRINCIPAL_SHELL, PIN_STORE_NAME, &id);
    if (rc == FS_ENOENT) return PIN_STORE_ABSENT;
    if (rc != FS_OK) return PIN_STORE_IO;

    struct fs_stat st;
    if (fs_stat(0, id, &st) != FS_OK) return PIN_STORE_IO;
    if (st.owner != PRINCIPAL_SHELL || st.perm != FS_PERM_DEFAULT || st.size != PIN_REC_BYTES)
        return PIN_STORE_INVALID;

    uint8_t record[PIN_REC_BYTES];
    if (fs_read(PRINCIPAL_SHELL, id, 0, record, sizeof record) != (int)sizeof record)
        return PIN_STORE_IO;
    return pin_import(pin, record, now_ms) == PIN_OK ? PIN_STORE_OK : PIN_STORE_INVALID;
}
