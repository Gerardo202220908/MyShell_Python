/*
 * VFS-URP -- Sistema de Archivos simulado sobre disco virtual
 * Sistemas Operativos (IF 0702) -- URP 2026-II -- Entregable 4
 *
 * Diseno: i-nodos con bitmap, punteros directos/indirectos, persistencia en
 *         un archivo contenedor, autenticacion con hash con salt, permisos
 *         UNIX rwx y ACL por usuario, monitor de referencia y bitacora.
 *
 * Compilacion: gcc -Wall -Wextra -Werror -O2 -std=c11 vfs.c -o vfs
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <errno.h>

/* ---------------------------------------------------------- geometria */
#define BS              512
#define NB              256
#define INODE_COUNT     64
#define INODE_SZ        64
#define DIRECT_PTRS     12
#define PTRS_PER_BLK    (BS / 2)
#define NAME_MAX_LEN    24
#define DENT_SZ         32
#define DENTS_PER_BLK   (BS / DENT_SZ)
#define ACL_MAX         4
#define ACL_PER_INO     (ACL_MAX * 4)

#define SUPER_B         0
#define BITMAP_B        1
#define INODE_B         2
#define INODE_NB        8
#define ACL_B           10
#define ACL_NB          2
#define JOURNAL_B       12
#define JOURNAL_NB      8
#define DATA_B          (JOURNAL_B + JOURNAL_NB)
#define DATA_NB         (NB - DATA_B)
#define VFS_MAGIC       0x56465331u   /* "VFS1" */

#define T_DIR           0x4000
#define T_FILE          0x8000
#define T_LINK          0xA000
#define PERM_MASK       0x01FF
#define SETUID_BIT      0x1000
#define STICKY_BIT      0x0200   /* bit 't' (01000) */

#define P_R             4
#define P_W             2
#define P_X             1

#define DISK_NAME       "vfs.disk"
#define LOG_NAME        "auditoria_seguridad.txt"
#define MAX_PATH        256

/* ------------------------------------------------------------ tipos */
typedef struct {
    uint8_t block[NB][BS];
} Disk;

typedef struct {
    const char *name;
    uint16_t uid;
    uint16_t gid;
    const char *salt;
    uint64_t hash;
} User;

/* hash FNV-1a de 64 bits calculado sobre salt + password (sin texto plano) */
static const User USERS[] = {
    { "root",   0,    0,    "RT", 0x3A6590CB822A3391ULL },
    { "ana",    1000, 1000, "AN", 0x3024AC0CF8EC1B20ULL },
    { "bob",    1001, 1001, "BO", 0x09A2AAA5A2F73CF7ULL },
    { "carla",  1002, 1002, "CA", 0x8BE621DB18D6DAB3ULL }
};
#define NUSERS ((int)(sizeof(USERS) / sizeof(USERS[0])))

/* --------------------------------------------------------- globales */
static Disk fs;
static FILE *disk_fp = NULL;
static int mounted = 0;
static int dirty = 0;
static uint16_t cwd_ino = 1;
static char cwd_path[MAX_PATH] = "/";
static char proc_user[32] = "(invitado)";
static uint16_t proc_uid = 0xFFFF;
static uint16_t proc_gid = 0xFFFF;
static int logged = 0;
static uint16_t cur_uid = 0xFFFF;
static uint16_t cur_gid = 0xFFFF;
static char cur_user[32] = "(invitado)";
static char journal[JOURNAL_NB * BS];
static int path_denied = 0;   /* 1 si resolve_path fallo por el monitor */

/* ----------------------------------------------------- io de blocks */
static uint16_t g16(int b, int o)
{
    return (uint16_t)((uint16_t)fs.block[b][o] |
                      ((uint16_t)fs.block[b][o + 1] << 8));
}

static void s16(int b, int o, uint16_t v)
{
    fs.block[b][o] = (uint8_t)(v & 0xFF);
    fs.block[b][o + 1] = (uint8_t)(v >> 8);
    dirty = 1;
}

static uint32_t g32(int b, int o)
{
    return (uint32_t)fs.block[b][o] |
           ((uint32_t)fs.block[b][o + 1] << 8) |
           ((uint32_t)fs.block[b][o + 2] << 16) |
           ((uint32_t)fs.block[b][o + 3] << 24);
}

static void s32(int b, int o, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        fs.block[b][o + i] = (uint8_t)(v >> (8 * i));
    dirty = 1;
}

/* ------------------------------------------------------ superbloque */
#define S_MAGIC       0
#define S_VERSION     4
#define S_BSIZE       6
#define S_NBLOCKS     8
#define S_NINODES     10
#define S_BITMAP      12
#define S_INODE       14
#define S_ACL         16
#define S_JOURNAL     18
#define S_DATA        20
#define S_FREE        22
#define S_USEDINO     24
#define S_JSTATE      26

static void super_init(void)
{
    s32(SUPER_B, S_MAGIC, VFS_MAGIC);
    s16(SUPER_B, S_VERSION, 1);
    s16(SUPER_B, S_BSIZE, BS);
    s16(SUPER_B, S_NBLOCKS, NB);
    s16(SUPER_B, S_NINODES, INODE_COUNT);
    s16(SUPER_B, S_BITMAP, BITMAP_B);
    s16(SUPER_B, S_INODE, INODE_B);
    s16(SUPER_B, S_ACL, ACL_B);
    s16(SUPER_B, S_JOURNAL, JOURNAL_B);
    s16(SUPER_B, S_DATA, DATA_B);
    s16(SUPER_B, S_FREE, DATA_NB);
    s16(SUPER_B, S_USEDINO, 0);
    s16(SUPER_B, S_JSTATE, 0);
}

static void super_show(void)
{
    printf("Superbloque: magic=0x%08X v%u | bloque=%u B | bloques=%u\n",
           g32(SUPER_B, S_MAGIC), g16(SUPER_B, S_VERSION),
           g16(SUPER_B, S_BSIZE), g16(SUPER_B, S_NBLOCKS));
    printf("  bitmap@%u  inodos@%u (%u)  ACL@%u  diario@%u  datos@%u (%u)\n",
           g16(SUPER_B, S_BITMAP), g16(SUPER_B, S_INODE), g16(SUPER_B, S_NINODES),
           g16(SUPER_B, S_ACL), g16(SUPER_B, S_JOURNAL),
           g16(SUPER_B, S_DATA), g16(SUPER_B, S_NBLOCKS) - g16(SUPER_B, S_DATA));
    printf("  libres=%u  inodos_usados=%u  bitacora=%lu B\n",
           g16(SUPER_B, S_FREE), g16(SUPER_B, S_USEDINO),
           (unsigned long)strlen(journal));
}

/* ------------------------------------------------------------ bitmap */
static int bit_get(int n)
{
    if (n < 0 || n >= NB)
        return 1;
    return (fs.block[BITMAP_B][n / 8] >> (n % 8)) & 1;
}

static void bit_set(int n, int v)
{
    if (n < 0 || n >= NB)
        return;
    int mask = 1 << (n % 8);
    if (v)
        fs.block[BITMAP_B][n / 8] |= (uint8_t)mask;
    else
        fs.block[BITMAP_B][n / 8] &= (uint8_t)~mask;
    dirty = 1;
}

static int alloc_block(void)
{
    for (int b = DATA_B; b < NB; b++) {
        if (!bit_get(b)) {
            bit_set(b, 1);
            memset(fs.block[b], 0, BS);
            uint16_t free_n = g16(SUPER_B, S_FREE);
            if (free_n > 0)
                s16(SUPER_B, S_FREE, free_n - 1);
            return b;
        }
    }
    return -1;
}

static void free_block(int b)
{
    if (b < DATA_B || b >= NB || !bit_get(b))
        return;
    bit_set(b, 0);
    s16(SUPER_B, S_FREE, (uint16_t)(g16(SUPER_B, S_FREE) + 1));
    memset(fs.block[b], 0, BS);
}

/* ------------------------------------------------------------ inodos */
static uint8_t *inode_ptr(uint16_t ino)
{
    if (ino < 1 || ino > INODE_COUNT)
        return NULL;
    size_t off = (size_t)(ino - 1) * INODE_SZ;
    return &fs.block[INODE_B + off / BS][off % BS];
}

#define I_MODE(i)  g16_mode(i)
#define I_UID(i)   g16_off(i, 2)
#define I_GID(i)   g16_off(i, 4)
#define I_NLINK(i) g16_off(i, 6)
#define I_SIZE(i)  g32_off(i, 8)
#define I_MTIME(i) g32_off(i, 16)
#define I_CTIME(i) g32_off(i, 20)
#define I_DIRECT(i, k) g16_off(i, 24 + 2 * (k))
#define I_IND1(i)  g16_off(i, 48)
#define I_IND2(i)  g16_off(i, 50)

static uint16_t g16_at(const uint8_t *p, int o);
static uint32_t g32_at(const uint8_t *p, int o);

static uint16_t g16_off(uint16_t ino, int off)
{
    uint8_t *p = inode_ptr(ino);
    return p ? g16_at(p, off) : 0;
}

static uint32_t g32_off(uint16_t ino, int off)
{
    uint8_t *p = inode_ptr(ino);
    return p ? g32_at(p, off) : 0;
}

static uint16_t g16_mode(uint16_t ino)
{
    return g16_off(ino, 0);
}

static uint16_t g16_at(const uint8_t *p, int o)
{
    return (uint16_t)((uint16_t)p[o] | ((uint16_t)p[o + 1] << 8));
}

static uint32_t g32_at(const uint8_t *p, int o)
{
    return (uint32_t)p[o] | ((uint32_t)p[o + 1] << 8) |
           ((uint32_t)p[o + 2] << 16) | ((uint32_t)p[o + 3] << 24);
}

static void s16_off(uint16_t ino, int off, uint16_t v)
{
    uint8_t *p = inode_ptr(ino);
    if (!p) return;
    p[off] = (uint8_t)(v & 0xFF);
    p[off + 1] = (uint8_t)(v >> 8);
    dirty = 1;
}

static void s32_off(uint16_t ino, int off, uint32_t v)
{
    uint8_t *p = inode_ptr(ino);
    if (!p) return;
    for (int i = 0; i < 4; i++)
        p[off + i] = (uint8_t)(v >> (8 * i));
    dirty = 1;
}

#define S_MODE(i,v)  s16_off(i, 0, v)
#define S_UID(i,v)   s16_off(i, 2, v)
#define S_GID(i,v)   s16_off(i, 4, v)
#define S_NLINK(i,v) s16_off(i, 6, v)
#define S_SIZE(i,v)  s32_off(i, 8, v)
#define S_MTIME(i,v) s32_off(i, 16, v)
#define S_CTIME(i,v) s32_off(i, 20, v)
#define S_DIRECT(i,k,v) s16_off(i, 24 + 2 * (k), v)
#define S_IND1(i,v)  s16_off(i, 48, v)
#define S_IND2(i,v)  s16_off(i, 50, v)

static int is_dir(uint16_t ino)
{
    return (I_MODE(ino) & T_DIR) != 0;
}

static uint32_t now32(void)
{
    return (uint32_t)time(NULL);
}

static uint16_t new_inode(uint16_t type, uint16_t mode, uint16_t uid, uint16_t gid)
{
    for (uint16_t i = 1; i <= INODE_COUNT; i++) {
        uint8_t *p = inode_ptr(i);
        if (p && g16_at(p, 0) == 0) {
            memset(p, 0, INODE_SZ);
            S_MODE(i, (uint16_t)(type | (mode & (PERM_MASK | STICKY_BIT))));
            S_UID(i, uid);
            S_GID(i, gid);
            S_NLINK(i, 1);
            S_SIZE(i, 0);
            S_MTIME(i, now32());
            S_CTIME(i, now32());
            s16(SUPER_B, S_USEDINO, (uint16_t)(g16(SUPER_B, S_USEDINO) + 1));
            return i;
        }
    }
    return 0;
}

static void free_inode(uint16_t ino)
{
    if (ino < 1 || ino > INODE_COUNT)
        return;
    uint8_t *p = inode_ptr(ino);
    if (!p) return;
    memset(p, 0, INODE_SZ);
    s16(SUPER_B, S_USEDINO, (uint16_t)(g16(SUPER_B, S_USEDINO) - 1));
}

/* Reserva un bloque; devuelve 0 (bloque invalido) si no hay espacio. */
static uint16_t alloc_block_u16(void)
{
    int b = alloc_block();
    return b < 0 ? 0 : (uint16_t)b;
}

/* ------------------------------------------------- tabla de bloques */
static int logical_block(uint16_t ino, uint32_t lb, int allocate)
{
    uint16_t ptr;
    if (lb < DIRECT_PTRS) {
        ptr = I_DIRECT(ino, (int)lb);
        if (!ptr && allocate) {
            ptr = alloc_block_u16();
            if (ptr) S_DIRECT(ino, (int)lb, ptr);
        }
        return ptr ? ptr : -1;
    }

    lb -= DIRECT_PTRS;
    if (lb < PTRS_PER_BLK) {
        ptr = I_IND1(ino);
        if (!ptr && allocate) {
            ptr = alloc_block_u16();
            if (ptr) {
                S_IND1(ino, ptr);
                memset(fs.block[ptr], 0, BS);
            }
        }
        if (!ptr) return -1;
        uint16_t next = g16(ptr, (int)(lb * 2));
        if (!next && allocate) {
            next = alloc_block_u16();
            if (next) s16(ptr, (int)(lb * 2), next);
        }
        return next ? next : -1;
    }

    lb -= PTRS_PER_BLK;
    uint32_t l1 = lb / PTRS_PER_BLK;
    uint32_t l2 = lb % PTRS_PER_BLK;
    if (l1 >= PTRS_PER_BLK)
        return -1;
    ptr = I_IND2(ino);
    if (!ptr && allocate) {
        ptr = alloc_block_u16();
        if (ptr) {
            S_IND2(ino, ptr);
            memset(fs.block[ptr], 0, BS);
        }
    }
    if (!ptr) return -1;
    uint16_t mid = g16(ptr, (int)(l1 * 2));
    if (!mid && allocate) {
        mid = alloc_block_u16();
        if (mid) {
            s16(ptr, (int)(l1 * 2), mid);
            memset(fs.block[mid], 0, BS);
        }
    }
    if (!mid) return -1;
    uint16_t next = g16(mid, (int)(l2 * 2));
    if (!next && allocate) {
        next = alloc_block_u16();
        if (next) s16(mid, (int)(l2 * 2), next);
    }
    return next ? next : -1;
}

static void free_inode_blocks(uint16_t ino)
{
    uint32_t nblocks = (I_SIZE(ino) + BS - 1) / BS;
    for (uint32_t lb = 0; lb < nblocks; lb++) {
        int b = logical_block(ino, lb, 0);
        if (b > 0) free_block(b);
    }
    uint16_t i1 = I_IND1(ino);
    if (i1) {
        for (int k = 0; k < PTRS_PER_BLK; k++) {
            uint16_t b = g16(i1, k * 2);
            if (b) free_block(b);
        }
        free_block(i1);
    }
    uint16_t i2 = I_IND2(ino);
    if (i2) {
        for (int k = 0; k < PTRS_PER_BLK; k++) {
            uint16_t mid = g16(i2, k * 2);
            if (!mid) continue;
            for (int j = 0; j < PTRS_PER_BLK; j++) {
                uint16_t b = g16(mid, j * 2);
                if (b) free_block(b);
            }
            free_block(mid);
        }
        free_block(i2);
    }
}

static void truncate_file(uint16_t ino)
{
    free_inode_blocks(ino);
    for (int k = 0; k < DIRECT_PTRS; k++)
        S_DIRECT(ino, k, 0);
    S_IND1(ino, 0);
    S_IND2(ino, 0);
    S_SIZE(ino, 0);
    S_MTIME(ino, now32());
}

/* Bloques (datos + indirectos) que ya posee el inodo. */
static uint32_t blocks_owned(uint16_t ino)
{
    uint32_t n = 0;
    for (int k = 0; k < DIRECT_PTRS; k++)
        if (I_DIRECT(ino, k)) n++;
    uint16_t i1 = I_IND1(ino);
    if (i1) {
        n++;
        for (int k = 0; k < PTRS_PER_BLK; k++)
            if (g16(i1, k * 2)) n++;
    }
    uint16_t i2 = I_IND2(ino);
    if (i2) {
        n++;
        for (int k = 0; k < PTRS_PER_BLK; k++) {
            uint16_t mid = g16(i2, k * 2);
            if (!mid) continue;
            n++;
            for (int j = 0; j < PTRS_PER_BLK; j++)
                if (g16(mid, j * 2)) n++;
        }
    }
    return n;
}

/* Bloques totales (datos + indirectos) que necesita un archivo de 'size' B. */
static uint32_t blocks_required(uint32_t size)
{
    uint32_t nb = (size + BS - 1) / BS;
    uint32_t req = nb;
    if (nb > DIRECT_PTRS) {
        req++;                                   /* indirecto simple */
        if (nb > DIRECT_PTRS + PTRS_PER_BLK) {
            uint32_t rest = nb - DIRECT_PTRS - PTRS_PER_BLK;
            req += 1 + (rest + PTRS_PER_BLK - 1) / PTRS_PER_BLK;
        }
    }
    return req;
}

/*
 * Escribe (o anexa) texto. Antes de tocar nada verifica que haya espacio:
 * si no cabe devuelve -1 y el archivo queda intacto (sin truncados a medias).
 */
static int file_write(uint16_t ino, const char *data, int append)
{
    if (!data) return -1;
    size_t len = strlen(data);
    uint32_t start = append ? I_SIZE(ino) : 0;
    uint64_t end64 = (uint64_t)start + len;
    uint64_t max_blocks = (uint64_t)DIRECT_PTRS + PTRS_PER_BLK +
                          (uint64_t)PTRS_PER_BLK * PTRS_PER_BLK;
    if (end64 > max_blocks * BS)
        return -1;
    uint32_t end = (uint32_t)end64;
    if (blocks_required(end) > (uint32_t)g16(SUPER_B, S_FREE) + blocks_owned(ino))
        return -1;

    if (!append)
        truncate_file(ino);
    size_t done = 0;
    while (done < len) {
        uint32_t pos = start + (uint32_t)done;
        uint32_t lb = pos / BS;
        int off = (int)(pos % BS);
        int phys = logical_block(ino, lb, 1);
        if (phys < 0)
            return -1;
        size_t chunk = BS - (size_t)off;
        if (chunk > len - done)
            chunk = len - done;
        memcpy(&fs.block[phys][off], data + done, chunk);
        dirty = 1;
        done += chunk;
    }
    if (end > I_SIZE(ino))
        S_SIZE(ino, end);
    S_MTIME(ino, now32());
    return 0;
}

static void file_read(uint16_t ino)
{
    uint32_t size = I_SIZE(ino);
    uint32_t done = 0;
    unsigned char last = 0;
    while (done < size) {
        uint32_t lb = done / BS;
        int off = (int)(done % BS);
        int phys = logical_block(ino, lb, 0);
        if (phys < 0)
            break;
        size_t chunk = BS - (size_t)off;
        if (chunk > size - done)
            chunk = size - done;
        fwrite(&fs.block[phys][off], 1, chunk, stdout);
        last = fs.block[phys][off + (int)chunk - 1];
        done += (uint32_t)chunk;
    }
    if (size && last != '\n')
        printf("\n");
}

/* -------------------------------------------------------------- ACL */
static uint8_t *acl_ptr(uint16_t ino)
{
    if (ino < 1 || ino > INODE_COUNT)
        return NULL;
    size_t off = (size_t)(ino - 1) * ACL_PER_INO;
    return &fs.block[ACL_B + off / BS][off % BS];
}

static int acl_get(uint16_t ino, uint16_t uid)
{
    uint8_t *p = acl_ptr(ino);
    if (!p) return -1;
    for (int i = 0; i < ACL_MAX; i++) {
        uint16_t u = (uint16_t)(p[i * 4] | (p[i * 4 + 1] << 8));
        if (u && u == uid)
            return p[i * 4 + 2];
    }
    return -1;
}

static int acl_set(uint16_t ino, uint16_t uid, uint8_t mask)
{
    uint8_t *p = acl_ptr(ino);
    if (!p) return 0;
    for (int i = 0; i < ACL_MAX; i++) {
        uint16_t u = (uint16_t)(p[i * 4] | (p[i * 4 + 1] << 8));
        if (u && u == uid) {
            p[i * 4 + 2] = (uint8_t)(mask & 7);
            dirty = 1;
            return 1;
        }
    }
    for (int i = 0; i < ACL_MAX; i++) {
        uint16_t u = (uint16_t)(p[i * 4] | (p[i * 4 + 1] << 8));
        if (!u) {
            p[i * 4] = (uint8_t)(uid & 0xFF);
            p[i * 4 + 1] = (uint8_t)(uid >> 8);
            p[i * 4 + 2] = (uint8_t)(mask & 7);
            p[i * 4 + 3] = 0;
            dirty = 1;
            return 1;
        }
    }
    return 0;   /* ACL llena */
}

static int acl_del(uint16_t ino, uint16_t uid)
{
    uint8_t *p = acl_ptr(ino);
    if (!p) return 0;
    for (int i = 0; i < ACL_MAX; i++) {
        uint16_t u = (uint16_t)(p[i * 4] | (p[i * 4 + 1] << 8));
        if (u && u == uid) {
            memset(p + i * 4, 0, 4);
            dirty = 1;
            return 1;
        }
    }
    return 0;
}

/* --------------------------------------------------- bitacora / UI */
static void journal_save(void)
{
    memcpy(fs.block[JOURNAL_B], journal, JOURNAL_NB * BS);
    dirty = 1;
}

/* Identidad del proceso VFS: por defecto es nadie; cambia con login/logout. */
static void set_principal(const char *name, uint16_t uid, uint16_t gid)
{
    snprintf(proc_user, sizeof(proc_user), "%s", name);
    proc_uid = uid;
    proc_gid = gid;
}

static void audit(const char *op, const char *path, int granted)
{
    /* el recorrido de rutas exitoso es ruido: solo se registran las denegaciones */
    if (granted && strcmp(op, "buscar_ruta") == 0)
        return;

    char line[128];
    int l = snprintf(line, sizeof(line), "%-10.10s|%-16.16s|%-36.36s|%s\n",
                     proc_user, op, path ? path : "-", granted ? "ALLOW" : "DENY");
    if (l < 0 || (size_t)l >= sizeof(line))
        return;

    /* 1) archivo de auditoria: se escribe SIEMPRE, sin limite */
    FILE *fp = fopen(LOG_NAME, "a");
    if (fp) {
        fputs(line, fp);
        fclose(fp);
    }

    /* 2) diario en disco: buffer circular; si se llena se descartan las
          lineas mas antiguas (nunca se pierden los eventos recientes) */
    size_t cap = sizeof(journal);
    size_t n = strlen(journal);
    while (n + (size_t)l + 1 > cap) {
        char *nl = strchr(journal, '\n');
        if (!nl) {
            journal[0] = '\0';
            n = 0;
            break;
        }
        memmove(journal, nl + 1, strlen(nl + 1) + 1);
        n = strlen(journal);
    }
    memcpy(journal + n, line, (size_t)l + 1);
    journal_save();
}

static const char *user_name(uint16_t uid)
{
    for (int i = 0; i < NUSERS; i++)
        if (USERS[i].uid == uid)
            return USERS[i].name;
    return "?";
}

static void mode_string(uint16_t ino, char out[12])
{
    uint16_t m = I_MODE(ino);
    uint16_t t = m & 0xF000;
    out[0] = (t == T_DIR) ? 'd' : (t == T_LINK) ? 'l' : (t == T_FILE) ? '-' : '?';
    const char *bits = "rwx";
    for (int i = 0; i < 9; i++) {
        int bit = 8 - i;
        out[1 + i] = (m & (1u << bit)) ? bits[i % 3] : '-';
    }
    if (m & STICKY_BIT)
        out[9] = (m & 1) ? 't' : 'T';
    out[10] = '\0';
    out[11] = '\0';
}

/* ------------------------------------------- monitor de referencia */
/*
 * Orden de evaluacion (como POSIX ACL): root -> propietario -> entrada ACL de
 * usuario (reemplaza a grupo/otros) -> grupo -> otros.
 */
static int effective_rights(uint16_t ino)
{
    if (proc_uid == 0xFFFF)
        return 0;
    if (proc_uid == 0)
        return 7;
    uint16_t mode = I_MODE(ino);
    if (I_UID(ino) == proc_uid)
        return (mode >> 6) & 7;
    int acl = acl_get(ino, proc_uid);
    if (acl >= 0)
        return acl & 7;
    if (I_GID(ino) == proc_gid)
        return (mode >> 3) & 7;
    return mode & 7;
}

static int monitor(uint16_t ino, int need, const char *op, const char *path)
{
    if (proc_uid == 0xFFFF) {
        audit(op, path, 0);
        printf("[MONITOR] DENEGADO: '%s' requiere sesion activa (login).\n", op);
        return 0;
    }
    int have = effective_rights(ino);
    int ok = (have & need) == need;
    audit(op, path, ok);
    if (!ok) {
        char m[12];
        mode_string(ino, m);
        printf("[MONITOR] DENEGADO: %s quiere %s sobre %s (%s, uid=%s, effective=%03o)\n",
               proc_user, (need & P_W) ? "escritura" : (need & P_R) ? "lectura" : "ejecucion",
               path ? path : "?", m, user_name(I_UID(ino)), (unsigned)have);
    }
    return ok;
}

/* ----------------------------------------------------- directorios */
static uint8_t *dent_at(uint16_t dirino, uint32_t lb, int slot)
{
    int phys = logical_block(dirino, lb, 0);
    if (phys < 0)
        return NULL;
    return &fs.block[phys][slot * DENT_SZ];
}

static uint16_t dir_find(uint16_t dirino, const char *name)
{
    if (!is_dir(dirino) || !name)
        return 0;
    uint32_t nblk = I_SIZE(dirino) / BS;
    for (uint32_t lb = 0; lb < nblk; lb++) {
        for (int s = 0; s < DENTS_PER_BLK; s++) {
            uint8_t *e = dent_at(dirino, lb, s);
            if (e && e[0] && strncmp((char *)e, name, NAME_MAX_LEN) == 0)
                return (uint16_t)(e[24] | (e[25] << 8));
        }
    }
    return 0;
}

static int dir_add(uint16_t dirino, const char *name, uint16_t child, uint8_t type)
{
    if (strlen(name) >= NAME_MAX_LEN)
        return 0;
    uint32_t nblk = I_SIZE(dirino) / BS;
    for (uint32_t lb = 0; lb < nblk; lb++) {
        for (int s = 0; s < DENTS_PER_BLK; s++) {
            uint8_t *e = dent_at(dirino, lb, s);
            if (e && !e[0]) {
                memset(e, 0, DENT_SZ);
                strncpy((char *)e, name, NAME_MAX_LEN - 1);
                e[24] = (uint8_t)(child & 0xFF);
                e[25] = (uint8_t)(child >> 8);
                e[26] = type;
                S_MTIME(dirino, now32());
                return 1;
            }
        }
    }
    int phys = logical_block(dirino, nblk, 1);
    if (phys < 0)
        return 0;
    S_SIZE(dirino, (nblk + 1) * BS);
    uint8_t *e = &fs.block[phys][0];
    memset(e, 0, DENT_SZ);
    strncpy((char *)e, name, NAME_MAX_LEN - 1);
    e[24] = (uint8_t)(child & 0xFF);
    e[25] = (uint8_t)(child >> 8);
    e[26] = type;
    S_MTIME(dirino, now32());
    return 1;
}

static int dir_remove_entry(uint16_t dirino, const char *name)
{
    uint32_t nblk = I_SIZE(dirino) / BS;
    for (uint32_t lb = 0; lb < nblk; lb++) {
        for (int s = 0; s < DENTS_PER_BLK; s++) {
            uint8_t *e = dent_at(dirino, lb, s);
            if (e && e[0] && strncmp((char *)e, name, NAME_MAX_LEN) == 0) {
                memset(e, 0, DENT_SZ);
                S_MTIME(dirino, now32());
                return 1;
            }
        }
    }
    return 0;
}

static int dir_empty(uint16_t dirino)
{
    uint32_t nblk = I_SIZE(dirino) / BS;
    for (uint32_t lb = 0; lb < nblk; lb++)
        for (int s = 0; s < DENTS_PER_BLK; s++) {
            uint8_t *e = dent_at(dirino, lb, s);
            if (e && e[0])
                return 0;
        }
    return 1;
}

static void dir_list(uint16_t dirino, int long_format)
{
    uint32_t nblk = I_SIZE(dirino) / BS;
    int count = 0;
    for (uint32_t lb = 0; lb < nblk; lb++) {
        for (int s = 0; s < DENTS_PER_BLK; s++) {
            uint8_t *e = dent_at(dirino, lb, s);
            if (!e || !e[0])
                continue;
            uint16_t ino = (uint16_t)(e[24] | (e[25] << 8));
            char m[12];
            mode_string(ino, m);
            if (long_format)
                printf("%s %3u %-8s %6u  %s\n", m, I_NLINK(ino),
                       user_name(I_UID(ino)), I_SIZE(ino), (char *)e);
            else
                printf("%-24s%s\n", (char *)e, e[26] == 1 ? "/" : "");
            count++;
        }
    }
    printf("(%d entradas)\n", count);
}

/* ----------------------------------------------------------- rutas */
static void normalize_path(const char *path, char out[MAX_PATH])
{
    char abs[MAX_PATH * 2];
    if (path && path[0] == '/') {
        snprintf(abs, sizeof(abs), "%s", path);
    } else {
        snprintf(abs, sizeof(abs), "%s/%s", strcmp(cwd_path, "/") == 0 ? "" : cwd_path,
                 path ? path : "");
    }
    char *parts[64];
    int n = 0;
    char tmp[MAX_PATH * 2];
    snprintf(tmp, sizeof(tmp), "%s", abs);
    char *tok = strtok(tmp, "/");
    while (tok && n < 64) {
        if (strcmp(tok, ".") == 0) {
            /* ignora */
        } else if (strcmp(tok, "..") == 0) {
            if (n > 0) n--;
        } else {
            parts[n++] = tok;
        }
        tok = strtok(NULL, "/");
    }
    snprintf(out, MAX_PATH, "/");
    if (n == 0)
        return;
    size_t pos = 1;
    for (int i = 0; i < n; i++) {
        int written = snprintf(out + pos, MAX_PATH - pos, "%s%s", i ? "/" : "", parts[i]);
        if (written < 0 || (size_t)written >= MAX_PATH - pos)
            break;
        pos += (size_t)written;
    }
}

/*
 * Resuelve una ruta. Devuelve 0 si la ruta es valida; ino_out es 0 si algun
 * componente no existe. Para descender por un directorio intermedio se exige
 * permiso de ejecucion/busqueda (x); el permiso sobre el objeto final lo
 * comprueba cada comando (r para cat/ls, w para write, etc.).
 */
static int resolve_path(const char *path, uint16_t *ino_out,
                        uint16_t *parent_out, char leaf_out[NAME_MAX_LEN])
{
    char abs[MAX_PATH];
    path_denied = 0;
    normalize_path(path, abs);
    uint16_t cur = 1;
    uint16_t parent = 1;
    char leaf[NAME_MAX_LEN] = "";
    char work[MAX_PATH * 2];
    snprintf(work, sizeof(work), "%s", abs);

    char *tok = strtok(work, "/");
    while (tok) {
        char next_leaf[NAME_MAX_LEN];
        snprintf(next_leaf, sizeof(next_leaf), "%s", tok);
        parent = cur;
        snprintf(leaf, sizeof(leaf), "%s", next_leaf);
        if (!is_dir(cur)) {
            cur = 0;
            break;
        }
        char *next = strtok(NULL, "/");
        if (!monitor(cur, P_X, "buscar_ruta", abs)) {
            path_denied = 1;
            cur = 0;
            break;
        }
        uint16_t child = dir_find(cur, next_leaf);
        if (!child) {
            cur = 0;
            break;
        }
        cur = child;
        tok = next;
    }
    if (ino_out) *ino_out = cur;
    if (parent_out) *parent_out = parent;
    if (leaf_out) snprintf(leaf_out, NAME_MAX_LEN, "%s", leaf);
    return cur ? 0 : -1;
}

/*
 * Resuelve el directorio padre y el ultimo componente de una ruta. Se usa
 * para crear/eliminar entradas: evita escribir en un padre distinto cuando
 * falta un directorio intermedio.
 */
static int resolve_parent(const char *path, uint16_t *parent_out,
                          char leaf_out[NAME_MAX_LEN])
{
    char abs[MAX_PATH * 2];
    normalize_path(path, abs);
    char *slash = strrchr(abs, '/');
    if (!slash || !slash[1])
        return -1;
    if (strlen(slash + 1) >= NAME_MAX_LEN) {
        printf("Error: nombre demasiado largo (maximo %d caracteres): %s\n",
               NAME_MAX_LEN - 1, slash + 1);
        path_denied = 1;
        return -1;
    }
    char leaf[NAME_MAX_LEN];
    snprintf(leaf, sizeof(leaf), "%s", slash + 1);
    char parent_path[MAX_PATH * 2];
    if (slash == abs)
        snprintf(parent_path, sizeof(parent_path), "/");
    else {
        *slash = '\0';
        snprintf(parent_path, sizeof(parent_path), "%s", abs);
    }
    uint16_t parent;
    if (resolve_path(parent_path, &parent, NULL, NULL) != 0 || !is_dir(parent))
        return -1;
    *parent_out = parent;
    snprintf(leaf_out, NAME_MAX_LEN, "%s", leaf);
    return 0;
}

/* ---------------------------------------------------------- montaje */
static int require_mount(void)
{
    if (!mounted) {
        printf("Error: el disco virtual no esta montado. Ejecute 'mount'.\n");
        return 0;
    }
    return 1;
}

static int disk_flush(void)
{
    if (!disk_fp || !dirty)
        return 0;
    if (fseek(disk_fp, 0, SEEK_SET) != 0)
        return -1;
    if (fwrite(fs.block, BS, NB, disk_fp) != NB)
        return -1;
    fflush(disk_fp);
    dirty = 0;
    return 0;
}

static void cmd_mkfs(void)
{
    memset(&fs, 0, sizeof(fs));
    memset(journal, 0, sizeof(journal));
    {   /* mkfs empieza un registro de auditoria nuevo */
        FILE *lg = fopen(LOG_NAME, "w");
        if (lg) fclose(lg);
    }
    super_init();
    for (int b = 0; b < DATA_B; b++)
        bit_set(b, 1);
    for (int b = JOURNAL_B; b < JOURNAL_B + JOURNAL_NB; b++)
        bit_set(b, 1);

    /* arbol inicial: /etc, /home/<usuario>, /shared */
    uint16_t root = new_inode(T_DIR, 0755, 0, 0);
    uint16_t etc = new_inode(T_DIR, 0755, 0, 0);
    uint16_t passw = new_inode(T_FILE, 0644, 0, 0);
    uint16_t shadow = new_inode(T_FILE, 0600, 0, 0);
    uint16_t home = new_inode(T_DIR, 0755, 0, 0);
    uint16_t ua = new_inode(T_DIR, 0700, 1000, 1000);
    uint16_t ub = new_inode(T_DIR, 0700, 1001, 1001);
    uint16_t uc = new_inode(T_DIR, 0700, 1002, 1002);
    uint16_t shared = new_inode(T_DIR, 01777, 0, 0);   /* sticky, como /tmp */
    uint16_t pub = new_inode(T_FILE, 0666, 0, 0);
    uint16_t conf = new_inode(T_FILE, 0600, 0, 0);
    uint16_t notas = new_inode(T_FILE, 0644, 1000, 1000);
    uint16_t prog = new_inode(T_FILE, 0640, 1001, 1001);

    char pw[256] = "", sh[256] = "";
    for (int i = 0; i < NUSERS; i++) {
        size_t la = strlen(pw), lb = strlen(sh);
        snprintf(pw + la, sizeof(pw) - la, "%s:x:%u:%u\n",
                 USERS[i].name, USERS[i].uid, USERS[i].gid);
        snprintf(sh + lb, sizeof(sh) - lb, "%s:%s:%016llx\n", USERS[i].name,
                 USERS[i].salt, (unsigned long long)USERS[i].hash);
    }
    file_write(passw, pw, 0);
    file_write(shadow, sh, 0);
    file_write(pub, "Archivo publico del directorio compartido.\n", 0);
    file_write(conf, "Clave confidencial: SO-2026-II-URP\n", 0);
    file_write(notas, "Hola, soy ana. Este archivo vive en el disco virtual.\n", 0);
    file_write(prog, "Avance del proyecto de Sistemas Operativos.\n", 0);

    /* 'confidencial.txt' queda con modo 0600 y sin entradas ACL:
       el permiso se otorgara mas adelante con setacl en la demostracion. */

    dir_add(root, "etc", etc, 1);
    dir_add(etc, "passwd", passw, 2);
    dir_add(etc, "shadow", shadow, 2);
    dir_add(root, "home", home, 1);
    dir_add(home, "ana", ua, 1);
    dir_add(home, "bob", ub, 1);
    dir_add(home, "carla", uc, 1);
    dir_add(ua, "notas.txt", notas, 2);
    dir_add(ub, "proyecto.txt", prog, 2);
    dir_add(root, "shared", shared, 1);
    dir_add(shared, "publico.txt", pub, 2);
    dir_add(shared, "confidencial.txt", conf, 2);

    if (disk_fp)
        fclose(disk_fp);
    disk_fp = fopen(DISK_NAME, "w+b");
    if (!disk_fp) {
        perror("mkfs: no se pudo crear " DISK_NAME);
        return;
    }
    disk_flush();
    mounted = 1;
    logged = 0;
    cur_uid = 0xFFFF;
    cur_gid = 0xFFFF;
    snprintf(cur_user, sizeof(cur_user), "(invitado)");
    set_principal("(invitado)", 0xFFFF, 0xFFFF);
    cwd_ino = 1;
    snprintf(cwd_path, sizeof(cwd_path), "/");
    printf("mkfs: disco virtual '%s' creado (%u bloques x %u B = %u KB)\n",
           DISK_NAME, NB, BS, (NB * BS) / 1024);
    printf("       %u inodos, %u bloques de datos libres, %u entradas iniciales\n",
           INODE_COUNT, g16(SUPER_B, S_FREE), 12);
    super_show();
}

static void cmd_mount(void)
{
    if (disk_fp)
        fclose(disk_fp);
    disk_fp = fopen(DISK_NAME, "r+b");
    if (!disk_fp) {
        if (!path_denied)
            printf("Error: no existe '%s'. Ejecute 'mkfs' primero.\n", DISK_NAME);
        return;
    }
    if (fread(fs.block, BS, NB, disk_fp) != NB) {
        printf("Error: el archivo contenedor esta corrupto o incompleto.\n");
        fclose(disk_fp);
        disk_fp = NULL;
        return;
    }
    if (g32(SUPER_B, S_MAGIC) != VFS_MAGIC) {
        printf("Error: magic invalido. Ejecute 'mkfs'.\n");
        fclose(disk_fp);
        disk_fp = NULL;
        return;
    }
    memcpy(journal, fs.block[JOURNAL_B], JOURNAL_NB * BS);
    journal[JOURNAL_NB * BS - 1] = '\0';
    /* al montar no hay credenciales vigentes: se exige login de nuevo */
    logged = 0;
    cur_uid = 0xFFFF;
    cur_gid = 0xFFFF;
    snprintf(cur_user, sizeof(cur_user), "(invitado)");
    set_principal("(invitado)", 0xFFFF, 0xFFFF);
    mounted = 1;
    dirty = 0;
    cwd_ino = 1;
    snprintf(cwd_path, sizeof(cwd_path), "/");
    printf("mount: '%s' montado en / (write-through).\n", DISK_NAME);
    super_show();
    printf("Bitacora: %ld caracteres de auditoria recuperados.\n", (long)strlen(journal));
}

static void cmd_unmount(void)
{
    if (!require_mount())
        return;
    disk_flush();
    fclose(disk_fp);
    disk_fp = NULL;
    mounted = 0;
    logged = 0;
    cur_uid = 0xFFFF;
    cur_gid = 0xFFFF;
    snprintf(cur_user, sizeof(cur_user), "(invitado)");
    set_principal("(invitado)", 0xFFFF, 0xFFFF);
    cwd_ino = 1;
    snprintf(cwd_path, sizeof(cwd_path), "/");
    printf("unmount: cambios sincronizados en '%s'.\n", DISK_NAME);
}

/* ------------------------------------------------------- comandos */
static void cmd_login(char **a)
{
    if (!require_mount())
        return;
    if (!a[1] || !a[2]) {
        printf("Uso: login <usuario> <password>\n");
        return;
    }
    for (int i = 0; i < NUSERS; i++) {
        if (strcmp(USERS[i].name, a[1]) == 0) {
            char input[128];
            snprintf(input, sizeof(input), "%s%s", USERS[i].salt, a[2]);
            /* FNV-1a sobre salt + password */
            uint64_t h = 0xcbf29ce484222325ULL;
            for (char *p = input; *p; p++) {
                h ^= (uint64_t)(unsigned char)*p;
                h *= 0x100000001b3ULL;
            }
            if (h == USERS[i].hash) {
                logged = 1;
                cur_uid = USERS[i].uid;
                cur_gid = USERS[i].gid;
                snprintf(cur_user, sizeof(cur_user), "%s", USERS[i].name);
                set_principal(USERS[i].name, USERS[i].uid, USERS[i].gid);
                audit("login", a[1], 1);
                printf("Autenticacion correcta: %s (uid=%u gid=%u).\n",
                       cur_user, cur_uid, cur_gid);
                return;
            }
            audit("login", a[1], 0);
            printf("Password incorrecto para '%s'.\n", a[1]);
            return;
        }
    }
    printf("Usuario desconocido: %s\n", a[1]);
}

static void cmd_users(void)
{
    printf("%-10s %6s %6s  %-4s  %s\n", "USUARIO", "UID", "GID", "SALT", "HASH(salt+pass)");
    for (int i = 0; i < NUSERS; i++)
        printf("%-10s %6u %6u  %-4s  %016llX\n", USERS[i].name,
               USERS[i].uid, USERS[i].gid, USERS[i].salt,
               (unsigned long long)USERS[i].hash);
    printf("Nota: no se almacena ninguna password en texto plano.\n");
}

static void cmd_cd(char **a)
{
    if (!require_mount())
        return;
    if (!a[1]) {
        printf("Uso: cd <ruta>\n");
        return;
    }
    uint16_t ino;
    if (resolve_path(a[1], &ino, NULL, NULL) != 0 || !is_dir(ino)) {
        if (!path_denied)
            printf("cd: no existe o no es directorio: %s\n", a[1]);
        return;
    }
    if (!monitor(ino, P_X, "cd", a[1]))
        return;
    cwd_ino = ino;
    normalize_path(a[1], cwd_path);
    printf("cwd = %s\n", cwd_path);
}

static void cmd_ls(char **a)
{
    if (!require_mount())
        return;
    int longf = 0;
    const char *path = ".";
    if (a[1] && strcmp(a[1], "-l") == 0) {
        longf = 1;
        path = a[2] ? a[2] : ".";
    } else if (a[1]) {
        path = a[1];
    }
    uint16_t ino;
    if (resolve_path(path, &ino, NULL, NULL) != 0) {
        if (!path_denied)
            printf("ls: ruta no encontrada: %s\n", path);
        return;
    }
    if (!monitor(ino, P_R, "leer_directorio", path))
        return;
    printf("%s:\n", path);
    dir_list(ino, longf);
}

static void cmd_stat(char **a)
{
    if (!require_mount())
        return;
    if (!a[1]) {
        printf("Uso: stat <ruta>\n");
        return;
    }
    uint16_t ino;
    if (resolve_path(a[1], &ino, NULL, NULL) != 0) {
        if (!path_denied)
            printf("stat: no existe: %s\n", a[1]);
        return;
    }
    char m[12];
    mode_string(ino, m);
    printf("Inodo %u  tipo=0x%04X  modo %s (0%03o permisos)  uid=%s(%u) gid=%u\n",
           ino, I_MODE(ino) & 0xF000, m, I_MODE(ino) & (PERM_MASK | STICKY_BIT),
           user_name(I_UID(ino)), I_UID(ino), I_GID(ino));
    printf("  tamano=%u B  enlaces=%u  mtime=%u  ctime=%u\n",
           I_SIZE(ino), I_NLINK(ino), I_MTIME(ino), I_CTIME(ino));
    printf("  directos:");
    for (int k = 0; k < DIRECT_PTRS; k++)
        printf(" %u", I_DIRECT(ino, k));
    printf("\n  indirecto_simple=%u  indirecto_doble=%u  ACL=", I_IND1(ino), I_IND2(ino));
    uint8_t *p = acl_ptr(ino);
    int any = 0;
    for (int k = 0; k < ACL_MAX; k++) {
        uint16_t u = (uint16_t)(p[k * 4] | (p[k * 4 + 1] << 8));
        if (u) {
            printf("%s:%03o ", user_name(u), p[k * 4 + 2]);
            any = 1;
        }
    }
    if (!any)
        printf("(vacia)");
    printf("\n");
}

static void cmd_cat(char **a)
{
    if (!require_mount())
        return;
    if (!a[1]) {
        printf("Uso: cat <ruta>\n");
        return;
    }
    uint16_t ino;
    if (resolve_path(a[1], &ino, NULL, NULL) != 0) {
        if (!path_denied)
            printf("cat: no existe: %s\n", a[1]);
        return;
    }
    if (is_dir(ino)) {
        printf("cat: es un directorio: %s\n", a[1]);
        return;
    }
    if (!monitor(ino, P_R, "leer_archivo", a[1]))
        return;
    file_read(ino);
}

static void cmd_create(char **a, int is_dir)
{
    if (!require_mount())
        return;
    if (!a[1]) {
        printf("Uso: %s <ruta>\n", is_dir ? "mkdir" : "touch");
        return;
    }
    uint16_t parent;
    char leaf[NAME_MAX_LEN];
    if (resolve_parent(a[1], &parent, leaf) != 0) {
        if (!path_denied)
            printf("%s: el directorio padre no existe: %s\n",
                   is_dir ? "mkdir" : "touch", a[1]);
        return;
    }
    if (!monitor(parent, P_W | P_X, "crear_entrada", a[1]))
        return;
    if (dir_find(parent, leaf)) {
        printf("%s: ya existe: %s\n", is_dir ? "mkdir" : "touch", a[1]);
        return;
    }
    uint16_t ino = new_inode(is_dir ? T_DIR : T_FILE,
                             is_dir ? 0755 : 0644, proc_uid, proc_gid);
    if (!ino) {
        printf("Error: tabla de inodos llena.\n");
        return;
    }
    if (!dir_add(parent, leaf, ino, is_dir ? 1 : 2)) {
        free_inode(ino);
        printf("Error: no se pudo agregar la entrada al directorio.\n");
        return;
    }
    audit(is_dir ? "mkdir" : "touch", a[1], 1);
    printf("Creado %s '%s' -> inodo %u\n", is_dir ? "directorio" : "archivo", leaf, ino);
}

static void cmd_write(char **a, int append)
{
    if (!require_mount())
        return;
    if (!a[1] || !a[2]) {
        printf("Uso: %s <ruta> \"<texto>\"\n", append ? "append" : "write");
        return;
    }
    uint16_t ino;
    if (resolve_path(a[1], &ino, NULL, NULL) != 0) {
        if (!path_denied)
            printf("%s: no existe: %s\n", append ? "append" : "write", a[1]);
        return;
    }
    if (is_dir(ino)) {
        printf("Error: %s es un directorio.\n", a[1]);
        return;
    }
    if (!monitor(ino, P_W, append ? "anexar" : "escribir", a[1]))
        return;
    if (file_write(ino, a[2], append) < 0) {
        printf("Error: disco virtual sin bloques libres.\n");
        return;
    }
    audit(append ? "append" : "write", a[1], 1);
    printf("Escrito en '%s' (%u bytes totales).\n", a[1], I_SIZE(ino));
}

/* Directorio con sticky bit: solo root, dueno del dir o dueno del archivo borran. */
static int sticky_ok(uint16_t parent, uint16_t ino, const char *path)
{
    if ((I_MODE(parent) & STICKY_BIT) && proc_uid != 0 &&
        proc_uid != I_UID(parent) && proc_uid != I_UID(ino)) {
        audit("eliminar_sticky", path, 0);
        printf("[MONITOR] DENEGADO: %s no puede eliminar %s "
               "(directorio con sticky bit, propietario=%s)\n",
               proc_user, path, user_name(I_UID(ino)));
        return 0;
    }
    return 1;
}

static void cmd_remove(char **a, int dir_mode)
{
    if (!require_mount())
        return;
    if (!a[1]) {
        printf("Uso: %s <ruta>\n", dir_mode ? "rmdir" : "rm");
        return;
    }
    uint16_t parent, ino = 0;
    char leaf[NAME_MAX_LEN];
    if (resolve_parent(a[1], &parent, leaf) != 0) {
        if (!path_denied)
            printf("%s: no existe: %s\n", dir_mode ? "rmdir" : "rm", a[1]);
        return;
    }
    if (!monitor(parent, P_W | P_X, "eliminar_entrada", a[1]))
        return;
    ino = dir_find(parent, leaf);
    if (!ino) {
        if (!path_denied)
            printf("%s: no existe: %s\n", dir_mode ? "rmdir" : "rm", a[1]);
        return;
    }
    if (dir_mode && !is_dir(ino)) {
        printf("rmdir: no es directorio: %s\n", a[1]);
        return;
    }
    if (!dir_mode && is_dir(ino)) {
        printf("rm: es un directorio, use rmdir: %s\n", a[1]);
        return;
    }
    if (!sticky_ok(parent, ino, a[1]))
        return;
    if (dir_mode && !dir_empty(ino)) {
        printf("rmdir: el directorio no esta vacio: %s\n", a[1]);
        return;
    }
    dir_remove_entry(parent, leaf);
    S_NLINK(ino, (uint16_t)(I_NLINK(ino) - 1));
    if (I_NLINK(ino) == 0) {
        free_inode_blocks(ino);
        acl_del(ino, 0);
        uint8_t *p = acl_ptr(ino);
        if (p)
            memset(p, 0, ACL_PER_INO);
        free_inode(ino);
    }
    audit(dir_mode ? "rmdir" : "rm", a[1], 1);
    printf("Eliminado: %s\n", a[1]);
}

/* chmod/setacl: solo el propietario o root; un invitado nunca. */
static int owner_or_root(uint16_t ino, const char *op, const char *path)
{
    if (proc_uid == 0xFFFF) {
        audit(op, path, 0);
        printf("[MONITOR] DENEGADO: '%s' requiere sesion activa (login).\n", op);
        return 0;
    }
    if (proc_uid == 0 || proc_uid == I_UID(ino))
        return 1;
    audit(op, path, 0);
    printf("%s: permiso denegado: solo el propietario o root pueden hacerlo.\n", op);
    return 0;
}

static void cmd_chmod(char **a)
{
    if (!require_mount())
        return;
    if (!a[1] || !a[2]) {
        printf("Uso: chmod <octal> <ruta>   (ej. chmod 640 archivo)\n");
        return;
    }
    char *end = NULL;
    long mode = strtol(a[1], &end, 8);
    if (*end || mode < 0 || mode > 01777) {
        printf("chmod: modo octal invalido: %s\n", a[1]);
        return;
    }
    uint16_t ino;
    if (resolve_path(a[2], &ino, NULL, NULL) != 0) {
        if (!path_denied)
            printf("chmod: no existe: %s\n", a[2]);
        return;
    }
    if (!owner_or_root(ino, "chmod", a[2]))
        return;
    uint16_t m = (uint16_t)((I_MODE(ino) & ~(uint16_t)(PERM_MASK | STICKY_BIT)) |
                            (uint16_t)mode);
    S_MODE(ino, m);
    S_CTIME(ino, now32());
    audit("chmod", a[2], 1);
    printf("chmod: '%s' ahora tiene modo 0%03lo\n", a[2], mode);
}

static void cmd_chown(char **a)
{
    if (!require_mount())
        return;
    if (!a[1] || !a[2]) {
        printf("Uso: chown <usuario> <ruta>  (requiere root)\n");
        return;
    }
    if (proc_uid != 0) {
        audit("chown", a[2], 0);
        printf("chown: permiso denegado: solo root puede cambiar el propietario.\n");
        return;
    }
    uint16_t ino;
    if (resolve_path(a[2], &ino, NULL, NULL) != 0) {
        if (!path_denied)
            printf("chown: no existe: %s\n", a[2]);
        return;
    }
    for (int i = 0; i < NUSERS; i++) {
        if (strcmp(USERS[i].name, a[1]) == 0) {
            S_UID(ino, USERS[i].uid);
            S_GID(ino, USERS[i].gid);
            S_CTIME(ino, now32());
            printf("chown: '%s' ahora pertenece a %s.\n", a[2], a[1]);
            audit("chown", a[2], 1);
            return;
        }
    }
    printf("chown: usuario desconocido: %s\n", a[1]);
}

static void cmd_acl(char **a, int set_mode)
{
    if (!require_mount())
        return;
    if (!a[1] || !a[2]) {
        printf("Uso: %s <ruta> <usuario> [rwx]\n", set_mode ? "setacl" : "getacl");
        return;
    }
    uint16_t ino;
    if (resolve_path(a[1], &ino, NULL, NULL) != 0) {
        if (!path_denied)
            printf("acl: no existe: %s\n", a[1]);
        return;
    }
    uint16_t uid = 0xFFFF;
    for (int i = 0; i < NUSERS; i++)
        if (strcmp(USERS[i].name, a[2]) == 0)
            uid = USERS[i].uid;
    if (uid == 0xFFFF) {
        printf("acl: usuario desconocido: %s\n", a[2]);
        return;
    }
    if (!set_mode) {
        printf("ACL de '%s': ", a[1]);
        uint8_t *p = acl_ptr(ino);
        int any = 0;
        for (int i = 0; i < ACL_MAX; i++) {
            uint16_t u = (uint16_t)(p[i * 4] | (p[i * 4 + 1] << 8));
            if (u) {
                printf("%s=%c%c%c ", user_name(u),
                       (p[i * 4 + 2] & 4) ? 'r' : '-',
                       (p[i * 4 + 2] & 2) ? 'w' : '-',
                       (p[i * 4 + 2] & 1) ? 'x' : '-');
                any = 1;
            }
        }
        if (!any)
            printf("(vacia)");
        printf("\n");
        return;
    }
    if (!a[3] || strlen(a[3]) > 3) {
        printf("Uso: setacl <ruta> <usuario> <rwx>\n");
        return;
    }
    if (!owner_or_root(ino, "setacl", a[1]))
        return;
    uint8_t mask = 0;
    for (char *p = a[3]; *p; p++) {
        if (*p == 'r') mask |= P_R;
        else if (*p == 'w') mask |= P_W;
        else if (*p == 'x') mask |= P_X;
        else if (*p == '-') { /* sin permiso en esa posicion */ }
        else {
            printf("setacl: mascara invalida: %s\n", a[3]);
            return;
        }
    }
    if (!acl_set(ino, uid, mask)) {
        printf("setacl: la ACL de '%s' esta llena (maximo %d entradas).\n", a[1], ACL_MAX);
        return;
    }
    audit("setacl", a[1], 1);
    printf("ACL actualizada: %s -> %s = %03o\n", a[1], a[2], (unsigned)mask);
}

static void cmd_link(char **a)
{
    if (!require_mount())
        return;
    if (!a[1] || !a[2]) {
        printf("Uso: ln <archivo_existente> <nuevo_enlace>\n");
        return;
    }
    uint16_t ino, parent;
    char leaf[NAME_MAX_LEN];
    if (resolve_path(a[1], &ino, NULL, NULL) != 0) {
        if (!path_denied)
            printf("ln: no existe: %s\n", a[1]);
        return;
    }
    if (is_dir(ino)) {
        printf("ln: no se permiten enlaces duros a directorios.\n");
        return;
    }
    if (resolve_parent(a[2], &parent, leaf) != 0) {
        if (!path_denied)
            if (!path_denied)
            printf("ln: el directorio destino no existe: %s\n", a[2]);
        return;
    }
    if (!monitor(parent, P_W | P_X, "crear_enlace", a[2]))
        return;
    if (dir_find(parent, leaf)) {
        printf("ln: ya existe el destino: %s\n", a[2]);
        return;
    }
    if (!dir_add(parent, leaf, ino, 2)) {
        printf("ln: no se pudo agregar la entrada al directorio.\n");
        return;
    }
    S_NLINK(ino, (uint16_t)(I_NLINK(ino) + 1));
    audit("ln", a[2], 1);
    printf("Enlace duro creado: %s -> inodo %u (nlink=%u)\n", leaf, ino, I_NLINK(ino));
}

static void cmd_df(void)
{
    if (!require_mount())
        return;
    uint16_t freeb = g16(SUPER_B, S_FREE);
    printf("Discos virtuales: %s\n", DISK_NAME);
    printf("  bloques: %u totales | %u usados | %u libres | %u B/bloque\n",
           NB, NB - freeb, freeb, BS);
    printf("  inodos:  %u totales | %u usados | %u libres\n",
           INODE_COUNT, g16(SUPER_B, S_USEDINO),
           INODE_COUNT - g16(SUPER_B, S_USEDINO));
    printf("  area de datos: bloques %u..%u\n", DATA_B, NB - 1);
}

static void cmd_bitmap(void)
{
    if (!require_mount())
        return;
    printf("Mapa de bits (1=ocupado, 0=libre), bloques 0..%d:\n", NB - 1);
    for (int b = 0; b < NB; b += 32) {
        printf("  %03d: ", b);
        for (int i = b; i < b + 32 && i < NB; i++)
            putchar(bit_get(i) ? '1' : '0');
        putchar('\n');
    }
}

static void cmd_inodes(void)
{
    if (!require_mount())
        return;
    printf("Tabla de inodos:\n");
    printf(" INO TIPO  MODO  UID   SIZE   NLINK  DIRECTOS\n");
    for (uint16_t i = 1; i <= INODE_COUNT; i++) {
        uint16_t m = I_MODE(i);
        if (!m)
            continue;
        uint16_t t = m & 0xF000;
        printf(" %3u  %c   0%04o %-5s %6u  %3u    ", i,
               (t == T_DIR) ? 'd' : (t == T_LINK) ? 'l' : (t == T_FILE) ? '-' : '?',
               m, user_name(I_UID(i)), I_SIZE(i), I_NLINK(i));
        int shown = 0;
        for (int k = 0; k < DIRECT_PTRS && shown < 6; k++)
            if (I_DIRECT(i, k)) {
                printf("%u ", I_DIRECT(i, k));
                shown++;
            }
        putchar('\n');
    }
}

static void cmd_journal(void)
{
    if (!require_mount())
        return;
    printf("Bitacora del monitor de referencia (diario en bloques %u-%u):\n",
           JOURNAL_B, JOURNAL_B + JOURNAL_NB - 1);
    printf("%s", journal[0] ? journal : "  (sin eventos)\n");
}

static void cmd_help(void)
{
    printf("VFS-URP -- comandos disponibles\n");
    printf("  mkfs | mount | unmount | sync | df | bitmap | inodes | journal\n");
    printf("  login <user> <pass> | logout | whoami | id | users\n");
    printf("  pwd | cd <ruta> | ls [-l] [ruta] | stat <ruta> | cat <ruta>\n");
    printf("  mkdir <ruta> | rmdir <ruta> | touch <ruta> | rm <ruta>\n");
    printf("  write <ruta> \"texto\" | append <ruta> \"texto\"\n");
    printf("  chmod <octal> <ruta> | chown <user> <ruta> | ln <orig> <dest>\n");
    printf("  setacl <ruta> <user> <rwx> | getacl <ruta> <user>\n");
    printf("  super | help | exit\n");
}

/* ------------------------------------------------------ tokenizador */
static int tokenize(char *line, char **argv, int max)
{
    int argc = 0;
    char *p = line;
    while (*p && argc < max - 1) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        if (*p == '"') {
            p++;
            argv[argc++] = p;
            while (*p && *p != '"')
                p++;
            if (*p)
                *p++ = '\0';
        } else {
            argv[argc++] = p;
            while (*p && *p != ' ' && *p != '\t')
                p++;
            if (*p)
                *p++ = '\0';
        }
    }
    argv[argc] = NULL;
    return argc;
}

/* ------------------------------------------------------------- main */
int main(void)
{
    printf("==========================================================\n");
    printf(" VFS-URP -- Sistema de Archivos simulado (i-nodos + ACL)\n");
    printf(" IF 0702 - Entregable 4 - Sistemas Operativos URP 2026-II\n");
    printf("==========================================================\n");
    printf("Escriba 'help' para ver los comandos. 'mkfs' crea el disco virtual.\n\n");

    char line[16384];   /* permite escribir bloques grandes de texto en la demo */
    char *argv[32];
    for (;;) {
        printf("%s@vfs:%s$ ", cur_user, cwd_path);
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin))
            break;
        line[strcspn(line, "\r\n")] = '\0';
        int argc = tokenize(line, argv, 32);
        if (argc == 0)
            continue;

        const char *c = argv[0];
        if (!strcmp(c, "exit") || !strcmp(c, "quit")) {
            if (mounted && disk_fp)
                disk_flush();
            printf("Saliendo de VFS-URP. Estado persistido.\n");
            break;
        } else if (!strcmp(c, "help")) {
            cmd_help();
        } else if (!strcmp(c, "mkfs")) {
            cmd_mkfs();
        } else if (!strcmp(c, "mount")) {
            cmd_mount();
        } else if (!strcmp(c, "unmount")) {
            cmd_unmount();
        } else if (!strcmp(c, "sync")) {
            if (require_mount()) {
                disk_flush();
                printf("sync: disco sincronizado.\n");
            }
        } else if (!strcmp(c, "super")) {
            if (require_mount())
                super_show();
        } else if (!strcmp(c, "df")) {
            cmd_df();
        } else if (!strcmp(c, "bitmap")) {
            cmd_bitmap();
        } else if (!strcmp(c, "inodes")) {
            cmd_inodes();
        } else if (!strcmp(c, "journal")) {
            cmd_journal();
        } else if (!strcmp(c, "login")) {
            cmd_login(argv);
        } else if (!strcmp(c, "logout")) {
            if (logged)
                audit("logout", cur_user, 1);
            logged = 0;
            cur_uid = 0xFFFF;
            cur_gid = 0xFFFF;
            snprintf(cur_user, sizeof(cur_user), "(invitado)");
            set_principal("(invitado)", 0xFFFF, 0xFFFF);
            printf("Sesion cerrada.\n");
        } else if (!strcmp(c, "whoami") || !strcmp(c, "id")) {
            printf("%s (uid=%u gid=%u) %s\n", cur_user, cur_uid, cur_gid,
                   logged ? "[autenticado]" : "[sin sesion]");
        } else if (!strcmp(c, "users")) {
            cmd_users();
        } else if (!strcmp(c, "pwd")) {
            printf("%s\n", cwd_path);
        } else if (!strcmp(c, "cd")) {
            cmd_cd(argv);
        } else if (!strcmp(c, "ls")) {
            cmd_ls(argv);
        } else if (!strcmp(c, "stat")) {
            cmd_stat(argv);
        } else if (!strcmp(c, "cat")) {
            cmd_cat(argv);
        } else if (!strcmp(c, "mkdir")) {
            cmd_create(argv, 1);
        } else if (!strcmp(c, "touch")) {
            cmd_create(argv, 0);
        } else if (!strcmp(c, "write")) {
            cmd_write(argv, 0);
        } else if (!strcmp(c, "append")) {
            cmd_write(argv, 1);
        } else if (!strcmp(c, "rm")) {
            cmd_remove(argv, 0);
        } else if (!strcmp(c, "rmdir")) {
            cmd_remove(argv, 1);
        } else if (!strcmp(c, "chmod")) {
            cmd_chmod(argv);
        } else if (!strcmp(c, "chown")) {
            cmd_chown(argv);
        } else if (!strcmp(c, "setacl")) {
            cmd_acl(argv, 1);
        } else if (!strcmp(c, "getacl")) {
            cmd_acl(argv, 0);
        } else if (!strcmp(c, "ln")) {
            cmd_link(argv);
        } else {
            printf("Comando desconocido: %s (use 'help')\n", c);
        }

        if (dirty && mounted && disk_fp)
            disk_flush();
    }

    if (disk_fp)
        fclose(disk_fp);
    return 0;
}
