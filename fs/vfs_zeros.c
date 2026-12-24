/*
 * vfs_zeros.c — Backend ZEROS para el VFS
 *
 * Envuelve la API de zeros_mount.h en el contrato vfs_ops_t.
 * Cada función simplemente hace cast de ctx a zeros_mount_t* y
 * delega en la función correspondiente de zeros_mount.c.
 *
 * Constructor: vfs_open_zeros(img_path)
 */

#define _POSIX_C_SOURCE 200809L

#include "vfs.h"
#include "zeros_mount.h"
#include <stdlib.h>
#include <string.h>

/* ── Operaciones ─────────────────────────────────────────── */

static void        z_close   (void *ctx)                              { zeros_mount_close   ((zeros_mount_t *)ctx); }
static int         z_cd      (void *ctx, const char *p)               { return zeros_cd         ((zeros_mount_t *)ctx, p); }
static const char *z_pwd     (void *ctx)                              { return zeros_pwd         ((zeros_mount_t *)ctx); }
static int         z_ls      (void *ctx, const char *p)               { return zeros_ls          ((zeros_mount_t *)ctx, p); }
static int         z_cat     (void *ctx, const char *p)               { return zeros_cat         ((zeros_mount_t *)ctx, p); }
static int         z_stat    (void *ctx, const char *p)               { return zeros_stat_path   ((zeros_mount_t *)ctx, p); }
static int         z_mkdir   (void *ctx, const char *p)               { return zeros_mkdir       ((zeros_mount_t *)ctx, p); }
static int         z_touch   (void *ctx, const char *p)               { return zeros_touch       ((zeros_mount_t *)ctx, p); }
static int         z_rm      (void *ctx, const char *p)               { return zeros_rm          ((zeros_mount_t *)ctx, p); }

static int z_write_file(void *ctx, const char *p, const void *d, uint32_t l) {
    return zeros_write_file((zeros_mount_t *)ctx, p, d, l);
}

static uint8_t *z_read_file(void *ctx, const char *p, uint32_t *l) {
    return zeros_read_file((zeros_mount_t *)ctx, p, l);
}

static char *z_path_complete(void *ctx, const char *t, int s) {
    return zeros_path_complete((zeros_mount_t *)ctx, t, s);
}

/* cb de adaptación: zeros_readdir pasa (name, ino, type, u); el VFS
 * solo necesita el nombre. Se saltan "." y ".." (contrato del VFS). */
typedef struct { int (*cb)(const char *name, void *u); void *u; } z_rd_wrap;
static int z_rd_cb(const char *name, uint32_t ino, uint32_t type, void *u) {
    (void)ino; (void)type;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return 0;
    z_rd_wrap *w = (z_rd_wrap *)u;
    return w->cb(name, w->u);
}

static int z_readdir(void *ctx, const char *p,
                     int (*cb)(const char *name, void *u), void *u) {
    z_rd_wrap w = { cb, u };
    return zeros_readdir((zeros_mount_t *)ctx, p, z_rd_cb, &w);
}

static int z_df(void *ctx, uint64_t out[4]) {
    return zeros_df((zeros_mount_t *)ctx, out);
}

static int z_chmod(void *ctx, const char *p, uint32_t mode) {
    return zeros_chmod((zeros_mount_t *)ctx, p, mode);
}

/* ── Vtable ──────────────────────────────────────────────── */

static const vfs_ops_t zeros_ops = {
    .close         = z_close,
    .cd            = z_cd,
    .pwd           = z_pwd,
    .ls            = z_ls,
    .cat           = z_cat,
    .stat_path     = z_stat,
    .mkdir         = z_mkdir,
    .touch         = z_touch,
    .write_file    = z_write_file,
    .rm            = z_rm,
    .read_file     = z_read_file,
    .path_complete = z_path_complete,
    .readdir       = z_readdir,
    .df            = z_df,
    .chmod         = z_chmod,
};

/* ── Constructor ─────────────────────────────────────────── */

vfs_t *vfs_open_zeros(const char *img_path) {
    zeros_mount_t *mnt = zeros_mount_open(img_path);
    if (!mnt) return NULL;

    vfs_t *v = malloc(sizeof(vfs_t));
    if (!v) { zeros_mount_close(mnt); return NULL; }

    v->ops     = &zeros_ops;
    v->ctx     = mnt;
    v->is_host = 0;
    return v;
}
