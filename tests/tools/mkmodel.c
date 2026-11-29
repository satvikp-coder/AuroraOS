/* tests/tools/mkmodel.c: host tool that writes an AURMODEL v1 model volume image (format: kernel/include/modelstore.h) for QEMU tests.
 *
 *   mkmodel [--corrupt-object N] [--corrupt-header] out.img name[:kind]=file [name[:kind]=file ...]
 *
 * kind is the table entry's u32 kind (decimal or 0x hex); it defaults to 0, so a spec without ":kind" produces exactly the bytes it always did.
 * (Names may not contain ':', so the suffix is unambiguous.) Kind 1 is the int8 matvec tensor of tests/programs/matvec_core.h.
 * Objects are laid out back to back after the table, each starting on a sector boundary, with zero tails. Digests are SHA-256 (kernel/crypto/sha256.c).
 * An uncorrupted image is re-checked with ms_parse() before it is written. The corruption options exist only so tests can build bad images:
 *   --corrupt-object N   flip one bit in the middle of object N's data (header and table stay valid: only the object digest fails)
 *   --corrupt-header     flip one bit in the header's own digest (byte 100); the magic is untouched, so the device is still identified as a model volume
 * Build: cc -std=c11 -Wall -Wextra -O1 -I kernel/include -o mkmodel tests/tools/mkmodel.c kernel/fs/modelstore.c kernel/crypto/sha256.c
 */
#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <modelstore.h>
#include <sha256.h>

static void p32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void p64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void digest(const void *d, size_t n, uint8_t out[32]) { struct sha256 c; sha256_init(&c); sha256_update(&c, d, n); sha256_final(&c, out); }
static int usage(void) { fprintf(stderr, "usage: mkmodel [--corrupt-object N] [--corrupt-header] out.img name[:kind]=file [name[:kind]=file ...]\n"); return 2; }

/* Append one object and hash the exact bytes written. The table is backfilled
 * only after all objects have been copied to the private output file. */
static int copy_object(FILE *dst, const char *path, uint8_t *entry, uint64_t *next)
{
    FILE *src = fopen(path, "rb");
    if (!src) { perror(path); return -1; }
    struct sha256 hash;
    sha256_init(&hash);
    uint8_t chunk[64 * 1024];
    uint64_t size = 0;
    uint64_t limit = (MS_MAX_TOTAL_SECTORS - *next) * MS_SECTOR;
    size_t n;
    int rc = -1;
    while ((n = fread(chunk, 1, sizeof(chunk), src)) != 0) {
        if (n > limit - size) { fprintf(stderr, "mkmodel: object exceeds volume limit\n"); goto done; }
        if (fwrite(chunk, 1, n, dst) != n) { perror("mkmodel: write"); goto done; }
        sha256_update(&hash, chunk, n);
        size += n;
    }
    if (ferror(src)) { perror(path); goto done; }
    if (!size) { fprintf(stderr, "mkmodel: %s: empty objects are not allowed\n", path); goto done; }
    uint64_t sectors = (size + MS_SECTOR - 1) / MS_SECTOR;
    static const uint8_t zero[MS_SECTOR];
    size_t padding = (size_t)(sectors * MS_SECTOR - size);
    if (fwrite(zero, 1, padding, dst) != padding) { perror("mkmodel: write"); goto done; }
    sha256_final(&hash, entry + 64);
    p64(entry + 32, size); p64(entry + 40, *next); p64(entry + 48, sectors);
    *next += sectors;
    rc = 0;
done:
    if (fclose(src) != 0) { perror(path); return -1; }
    return rc;
}

int main(int argc, char **argv)
{
    long corrupt_obj = -1; int corrupt_hdr = 0, a = 1;
    for (; a < argc && strncmp(argv[a], "--", 2) == 0; a++) {
        if (strcmp(argv[a], "--corrupt-object") == 0 && a + 1 < argc) corrupt_obj = strtol(argv[++a], NULL, 10);
        else if (strcmp(argv[a], "--corrupt-header") == 0) corrupt_hdr = 1;
        else return usage();
    }
    if (a >= argc) return usage();
    const char *out = argv[a++];
    uint32_t n = (uint32_t)(argc - a);
    if (n > MS_MAX_OBJECTS) { fprintf(stderr, "mkmodel: at most %u objects\n", MS_MAX_OBJECTS); return 1; }
    if (corrupt_obj >= (long)n) { fprintf(stderr, "mkmodel: --corrupt-object %ld: no such object\n", corrupt_obj); return 1; }

    uint8_t h[MS_SECTOR] = {0}, t[MS_MAX_OBJECTS * MS_ENTRY] = {0};
    const char *paths[MS_MAX_OBJECTS];
    uint32_t tn = (n * MS_ENTRY + MS_SECTOR - 1) / MS_SECTOR;
    uint64_t next = 1 + tn;
    for (uint32_t i = 0; i < n; i++) {
        const char *arg = argv[a + i], *eq = strchr(arg, '=');
        const char *colon = eq ? memchr(arg, ':', (size_t)(eq - arg)) : NULL, *nend = colon ? colon : eq;
        if (!eq || nend == arg || (size_t)(nend - arg) > MS_NAME_MAX) { fprintf(stderr, "mkmodel: bad object spec '%s' (want name[:kind]=file, name 1..%u chars)\n", arg, MS_NAME_MAX); return 1; }
        uint8_t *entry = t + i * MS_ENTRY;
        if (colon) {
            char *end = NULL; unsigned long k = strtoul(colon + 1, &end, 0);
            if (end == colon + 1 || end != eq || k > 0xFFFFFFFFul) { fprintf(stderr, "mkmodel: bad kind in '%s'\n", arg); return 1; }
            p32(entry + 56, (uint32_t)k);
        }
        memcpy(entry, arg, (size_t)(nend - arg));
        paths[i] = eq + 1;
    }

    const char *slash = strrchr(out, '/');
    size_t dirlen = slash ? (size_t)(slash - out + 1) : 0;
    char *tmp = malloc(dirlen + sizeof(".mkmodel.XXXXXX"));
    if (!tmp) { perror("mkmodel"); return 1; }
    memcpy(tmp, out, dirlen);
    memcpy(tmp + dirlen, ".mkmodel.XXXXXX", sizeof(".mkmodel.XXXXXX"));
    int fd = mkstemp(tmp);
    if (fd < 0) { perror(out); free(tmp); return 1; }
    FILE *f = fdopen(fd, "w+b");
    int status = 1;
    if (!f) { perror(tmp); close(fd); goto done; }
    if (fseeko(f, (off_t)next * MS_SECTOR, SEEK_SET) != 0) { perror(tmp); goto done; }
    for (uint32_t i = 0; i < n; ++i) {
        if (copy_object(f, paths[i], t + i * MS_ENTRY, &next) != 0) goto done;
    }
    if (!n && fwrite(h, 1, MS_SECTOR, f) != MS_SECTOR) { perror(tmp); goto done; }
    uint64_t total = next < 2 ? 2 : next;
    memcpy(h, "AURMODEL", 8);
    p32(h + 8, 1); p32(h + 12, MS_SECTOR); p64(h + 16, total); p32(h + 24, n); p32(h + 28, 1); p32(h + 32, tn); p32(h + 36, 0);
    digest(t, (size_t)n * MS_ENTRY, h + 64);
    digest(h, 96, h + 96);

    struct ms_volume v;
    int rc = ms_parse(h, t, (size_t)tn * MS_SECTOR, &v);
    if (rc != MS_OK) { fprintf(stderr, "mkmodel: internal error: the image does not parse (%d)\n", rc); goto done; }
    if (corrupt_obj >= 0) {
        const struct ms_object *object = &v.obj[corrupt_obj];
        off_t midpoint = (off_t)(object->first_sector * MS_SECTOR + object->size / 2);
        int byte;
        if (fseeko(f, midpoint, SEEK_SET) || (byte = fgetc(f)) == EOF ||
            fseeko(f, midpoint, SEEK_SET) || fputc(byte ^ 1, f) == EOF) { perror(tmp); goto done; }
    }
    if (corrupt_hdr) h[100] ^= 0x01;
    if (fseeko(f, 0, SEEK_SET) || fwrite(h, 1, sizeof(h), f) != sizeof(h) ||
        fwrite(t, MS_SECTOR, tn, f) != tn) { perror(tmp); goto done; }
    /* Keep the private file private while under construction; publish ordinary
     * permissions compatible with fopen("wb") only once all bytes are written. */
    struct stat previous;
    mode_t permissions;
    if (stat(out, &previous) == 0) {
        if (!S_ISREG(previous.st_mode)) {
            fprintf(stderr, "mkmodel: %s is not a regular output file\n", out);
            goto done;
        }
        permissions = previous.st_mode & 0777;
    }
    else if (errno == ENOENT) {
        mode_t mask = umask(0);
        umask(mask);
        permissions = 0666 & ~mask;
    } else { perror(out); goto done; }
    if (fflush(f) || fchmod(fd, permissions)) { perror(tmp); goto done; }
    if (fclose(f)) { f = NULL; perror(tmp); goto done; }
    f = NULL;
    if (rename(tmp, out)) { perror(out); goto done; }
    printf("mkmodel: %s: %u objects, %llu sectors%s%s\n", out, n, (unsigned long long)total, corrupt_obj >= 0 ? " (object corrupted)" : "", corrupt_hdr ? " (header corrupted)" : "");
    status = 0;
done:
    if (f) fclose(f);
    if (status) unlink(tmp);
    free(tmp);
    return status;
}
