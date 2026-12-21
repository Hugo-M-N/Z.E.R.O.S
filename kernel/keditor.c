/*
 * keditor.c — Editor nano-like para el kernel Z.E.R.O.S
 *
 * Controles:
 *   Flechas          Mover cursor
 *   Inicio / Fin     Principio / fin de línea
 *   Re Pág / Av Pág  Scroll rápido
 *   Backspace / Supr Borrar atrás / adelante
 *   Enter            Nueva línea (auto-indentación)
 *   Tab              4 espacios
 *   Ctrl+S           Guardar
 *   Ctrl+Q           Salir (pide confirmación si hay cambios)
 *   Ctrl+Z           Deshacer (hasta 10 niveles)
 */

#include "keditor.h"
#include "console.h"
#include "input.h"
#include "kstring.h"
#include "heap.h"

/* ── VGA ─────────────────────────────────────────────────*/
#define ED_COLS      80
#define ED_ROWS      25
#define ED_TEXT_ROWS (ED_ROWS - 2)          /* 23 filas de contenido */
#define VGA_NORM     ((unsigned short)0x0700) /* blanco sobre negro   */
#define VGA_STAT     ((unsigned short)0x7000) /* negro sobre blanco   */
#define VGA_HINT     ((unsigned short)0x0300) /* cian sobre negro     */

static volatile unsigned short *const ED_VGA =
    (volatile unsigned short *)0xB8000;

/* ── Códigos de entrada ──────────────────────────────────*/
#define KEY_PGUP  0x01
#define KEY_PGDN  0x02
#define KEY_UP    0x03
#define KEY_DOWN  0x04
#define KEY_LEFT  0x05
#define KEY_RIGHT 0x06
#define KEY_DEL   0x07
#define KEY_HOME  0x0B
#define KEY_END   0x0C
#define CTRL_Q    0x11
#define CTRL_S    0x13
#define CTRL_Z    0x1A

/* ── Structs ─────────────────────────────────────────────*/
typedef struct { char *data; unsigned int len, cap; } EdLine;
typedef struct { char *text; unsigned int len; int cx, cy; } UndoSnap;

#define UNDO_MAX 10

typedef struct {
    EdLine  *lines;
    int      nlines, lines_cap;
    int      cx, cy, rowoff;
    int      dirty, quit_confirm, should_quit;
    char     filename[256];
    char     statusmsg[80];
    kzeros_mount_t *fs;
    UndoSnap undo[UNDO_MAX];
    int      undo_count;
} EdState;

/* ── Helpers ─────────────────────────────────────────────*/

static void *ed_realloc(void *p, unsigned int old_sz, unsigned int new_sz) {
    void *n = kmalloc(new_sz);
    if (!n) return p;
    if (p) { memcpy(n, p, old_sz < new_sz ? old_sz : new_sz); kfree(p); }
    return n;
}

static void uint_str(char *buf, unsigned int n, int *len) {
    if (n == 0) { buf[0] = '0'; buf[1] = '\0'; *len = 1; return; }
    char tmp[12]; int i = 0;
    while (n) { tmp[i++] = (char)('0' + n % 10); n /= 10; }
    *len = i;
    for (int j = 0; j < i; j++) buf[j] = tmp[i - 1 - j];
    buf[i] = '\0';
}

/* ── VGA helpers ─────────────────────────────────────────*/

static void vga_fill_row(int r, unsigned short attr) {
    for (int x = 0; x < ED_COLS; x++)
        ED_VGA[r * ED_COLS + x] = (unsigned short)' ' | attr;
}

static void vga_write_row(int r, const char *s, int n, unsigned short attr) {
    vga_fill_row(r, attr);
    for (int x = 0; x < n && x < ED_COLS; x++)
        ED_VGA[r * ED_COLS + x] = (unsigned short)(unsigned char)s[x] | attr;
}

static int vga_puts(int r, int c, const char *s, unsigned short attr) {
    while (*s && c < ED_COLS)
        ED_VGA[r * ED_COLS + c++] = (unsigned short)(unsigned char)*s++ | attr;
    return c;
}

static void vga_putint(int r, int *c, unsigned int n, unsigned short attr) {
    char buf[12]; int len;
    uint_str(buf, n, &len);
    for (int i = 0; i < len && *c < ED_COLS; i++)
        ED_VGA[r * ED_COLS + (*c)++] = (unsigned short)(unsigned char)buf[i] | attr;
}

static void vga_cursor(int r, int c) {
    unsigned int pos = (unsigned int)(r * ED_COLS + c);
    __asm__ volatile("outb %0,%1"::"a"((unsigned char)0x0F),"Nd"((unsigned short)0x3D4));
    __asm__ volatile("outb %0,%1"::"a"((unsigned char)(pos & 0xFF)),"Nd"((unsigned short)0x3D5));
    __asm__ volatile("outb %0,%1"::"a"((unsigned char)0x0E),"Nd"((unsigned short)0x3D4));
    __asm__ volatile("outb %0,%1"::"a"((unsigned char)((pos >> 8) & 0xFF)),"Nd"((unsigned short)0x3D5));
}

/* ── Operaciones de línea ────────────────────────────────*/

static void line_grow(EdLine *l, unsigned int need) {
    if (need >= l->cap) {
        unsigned int nc = need + 64;
        l->data = (char *)ed_realloc(l->data, l->cap, nc);
        l->cap  = nc;
    }
}

static void line_insert_char(EdLine *l, int at, char c) {
    if (at < 0 || (unsigned int)at > l->len) at = (int)l->len;
    line_grow(l, l->len + 2);
    memmove(l->data + at + 1, l->data + at, l->len - (unsigned int)at);
    l->data[at] = c;
    l->data[++l->len] = '\0';
}

static void line_delete_char(EdLine *l, int at) {
    if (at < 0 || (unsigned int)at >= l->len) return;
    memmove(l->data + at, l->data + at + 1, l->len - (unsigned int)at);
    l->data[--l->len] = '\0';
}

static void line_append_str(EdLine *l, const char *s, unsigned int n) {
    line_grow(l, l->len + n + 1);
    memcpy(l->data + l->len, s, n);
    l->len += n;
    l->data[l->len] = '\0';
}

/* ── Operaciones del editor ──────────────────────────────*/

static void ed_add_line(EdState *e, const char *s, unsigned int slen) {
    if (e->nlines >= e->lines_cap) {
        int nc = e->lines_cap + 16;
        e->lines = (EdLine *)ed_realloc(e->lines,
            (unsigned int)e->lines_cap * sizeof(EdLine),
            (unsigned int)nc            * sizeof(EdLine));
        e->lines_cap = nc;
    }
    EdLine *l = &e->lines[e->nlines];
    l->cap  = slen + 64;
    l->data = (char *)kmalloc(l->cap);
    l->len  = 0;
    l->data[0] = '\0';
    line_append_str(l, s, slen);
    e->nlines++;
}

static void ed_insert_char(EdState *e, char c) {
    if (e->cy == e->nlines) ed_add_line(e, "", 0);
    line_insert_char(&e->lines[e->cy], e->cx, c);
    e->cx++;
    e->dirty = 1;
}

static int line_indent_len(EdLine *l) {
    unsigned int i = 0;
    while (i < l->len && (l->data[i] == ' ' || l->data[i] == '\t')) i++;
    return (int)i;
}

static void ed_insert_newline(EdState *e) {
    char ind[256]; int indent = 0;
    if (e->cy < e->nlines) {
        indent = line_indent_len(&e->lines[e->cy]);
        if (indent > 255) indent = 255;
        memcpy(ind, e->lines[e->cy].data, (unsigned int)indent);
    }
    ind[indent] = '\0';

    if (e->cy == e->nlines) {
        ed_add_line(e, ind, (unsigned int)indent);
    } else {
        EdLine *cur = &e->lines[e->cy];
        int rest_len = (int)cur->len - e->cx;
        if (rest_len < 0) rest_len = 0;
        char *rest = cur->data + e->cx;

        if (e->nlines >= e->lines_cap) {
            int nc = e->lines_cap + 16;
            e->lines = (EdLine *)ed_realloc(e->lines,
                (unsigned int)e->lines_cap * sizeof(EdLine),
                (unsigned int)nc            * sizeof(EdLine));
            e->lines_cap = nc;
        }
        memmove(&e->lines[e->cy + 2], &e->lines[e->cy + 1],
                (unsigned int)(e->nlines - e->cy - 1) * sizeof(EdLine));
        e->nlines++;

        EdLine *newl = &e->lines[e->cy + 1];
        newl->cap  = (unsigned int)(indent + rest_len) + 64;
        newl->data = (char *)kmalloc(newl->cap);
        newl->len  = 0; newl->data[0] = '\0';
        line_append_str(newl, ind, (unsigned int)indent);
        line_append_str(newl, rest, (unsigned int)rest_len);

        cur->len = (unsigned int)e->cx;
        cur->data[cur->len] = '\0';
    }
    e->cy++;
    e->cx = indent;
    e->dirty = 1;
}

static void ed_delete_back(EdState *e) {
    if (e->cy == e->nlines) return;
    EdLine *cur = &e->lines[e->cy];
    if (e->cx > 0) {
        line_delete_char(cur, e->cx - 1);
        e->cx--;
        e->dirty = 1;
    } else if (e->cy > 0) {
        EdLine *prev = &e->lines[e->cy - 1];
        e->cx = (int)prev->len;
        line_append_str(prev, cur->data, cur->len);
        kfree(cur->data);
        memmove(&e->lines[e->cy], &e->lines[e->cy + 1],
                (unsigned int)(e->nlines - e->cy - 1) * sizeof(EdLine));
        e->nlines--;
        e->cy--;
        e->dirty = 1;
    }
}

static void ed_delete_fwd(EdState *e) {
    if (e->cy == e->nlines) return;
    EdLine *cur = &e->lines[e->cy];
    if (e->cx < (int)cur->len) {
        line_delete_char(cur, e->cx);
        e->dirty = 1;
    } else if (e->cy < e->nlines - 1) {
        EdLine *next = &e->lines[e->cy + 1];
        line_append_str(cur, next->data, next->len);
        kfree(next->data);
        memmove(&e->lines[e->cy + 1], &e->lines[e->cy + 2],
                (unsigned int)(e->nlines - e->cy - 2) * sizeof(EdLine));
        e->nlines--;
        e->dirty = 1;
    }
}

static void ed_clamp(EdState *e) {
    if (e->cy < 0) e->cy = 0;
    if (e->cy > e->nlines) e->cy = e->nlines;
    int ll = (e->cy < e->nlines) ? (int)e->lines[e->cy].len : 0;
    if (e->cx < 0) e->cx = 0;
    if (e->cx > ll) e->cx = ll;
}

/* ── Undo ────────────────────────────────────────────────*/

static void ed_snap_push(EdState *e) {
    unsigned int total = 0;
    for (int i = 0; i < e->nlines; i++) total += e->lines[i].len + 1;
    char *text = (char *)kmalloc(total + 1);
    if (!text) return;

    unsigned int off = 0;
    for (int i = 0; i < e->nlines; i++) {
        memcpy(text + off, e->lines[i].data, e->lines[i].len);
        off += e->lines[i].len;
        text[off++] = '\n';
    }
    text[off] = '\0';

    if (e->undo_count == UNDO_MAX) {
        kfree(e->undo[0].text);
        memmove(&e->undo[0], &e->undo[1],
                (unsigned int)(UNDO_MAX - 1) * sizeof(UndoSnap));
        e->undo_count--;
    }
    e->undo[e->undo_count++] = (UndoSnap){ text, off, e->cx, e->cy };
}

static void ed_snap_pop(EdState *e) {
    if (e->undo_count == 0) {
        k_strncpy(e->statusmsg, "  Nada que deshacer", 79);
        return;
    }
    for (int i = 0; i < e->nlines; i++) kfree(e->lines[i].data);
    e->nlines = 0;

    int idx = --e->undo_count;
    char *text = e->undo[idx].text;
    char *p    = text, *end = text + e->undo[idx].len;
    while (p < end) {
        char *nl = (void*)0;
        for (char *q = p; q < end; q++) { if (*q == '\n') { nl = q; break; } }
        unsigned int llen = nl ? (unsigned int)(nl - p) : (unsigned int)(end - p);
        ed_add_line(e, p, llen);
        p = nl ? nl + 1 : end;
    }
    if (e->nlines == 0) ed_add_line(e, "", 0);

    e->cx = e->undo[idx].cx; e->cy = e->undo[idx].cy;
    ed_clamp(e);
    e->dirty = 1;
    kfree(text);
    e->undo[idx].text = (void*)0;

    char msg[80]; int n = 0;
    const char *s = "  Deshacer (";
    while (*s) msg[n++] = *s++;
    char ns[8]; int nl2; uint_str(ns, (unsigned int)e->undo_count, &nl2);
    for (int i = 0; i < nl2; i++) msg[n++] = ns[i];
    s = " restantes)"; while (*s) msg[n++] = *s++;
    msg[n] = '\0';
    k_strncpy(e->statusmsg, msg, 79);
}

/* ── Guardar ─────────────────────────────────────────────*/

static void ed_save(EdState *e) {
    if (!e->filename[0]) {
        k_strncpy(e->statusmsg, "  Sin nombre — no se puede guardar", 79);
        return;
    }
    unsigned int total = 0;
    for (int i = 0; i < e->nlines; i++) total += e->lines[i].len + 1;
    char *buf = (char *)kmalloc(total + 1);
    if (!buf) { k_strncpy(e->statusmsg, "  Error: sin memoria", 79); return; }

    unsigned int off = 0;
    for (int i = 0; i < e->nlines; i++) {
        memcpy(buf + off, e->lines[i].data, e->lines[i].len);
        off += e->lines[i].len;
        buf[off++] = '\n';
    }
    buf[off] = '\0';

    if (kzeros_write_file(e->fs, e->filename, buf, off) == 0) {
        e->dirty = 0; e->quit_confirm = 1;
        char msg[80]; int n = 0;
        const char *s = "  Guardado: "; while (*s) msg[n++] = *s++;
        char ns[12]; int nl2; uint_str(ns, off, &nl2);
        for (int i = 0; i < nl2; i++) msg[n++] = ns[i];
        s = " bytes"; while (*s) msg[n++] = *s++;
        msg[n] = '\0';
        k_strncpy(e->statusmsg, msg, 79);
    } else {
        k_strncpy(e->statusmsg, "  Error al guardar", 79);
    }
    kfree(buf);
}

/* ── Cargar ──────────────────────────────────────────────*/

static int ed_load(EdState *e, const char *path) {
    unsigned int len = 0;
    char *raw = kzeros_read_file(e->fs, path, &len);

    if (!raw) {
        if (kzeros_touch(e->fs, path) < 0) return -1;
        ed_add_line(e, "", 0);
        return 0;
    }

    char *p = raw, *end = raw + len;
    while (p < end) {
        char *nl = (void*)0;
        for (char *q = p; q < end; q++) { if (*q == '\n') { nl = q; break; } }
        unsigned int llen = nl ? (unsigned int)(nl - p) : (unsigned int)(end - p);
        ed_add_line(e, p, llen);
        p = nl ? nl + 1 : end;
    }
    if (e->nlines == 0) ed_add_line(e, "", 0);
    kfree(raw);
    e->dirty = 0;
    return 0;
}

/* ── Renderizado ─────────────────────────────────────────*/

static void ed_draw(EdState *e) {
    /* Ajustar scroll */
    if (e->cy < e->rowoff) e->rowoff = e->cy;
    if (e->cy >= e->rowoff + ED_TEXT_ROWS) e->rowoff = e->cy - ED_TEXT_ROWS + 1;

    /* Filas de contenido */
    for (int y = 0; y < ED_TEXT_ROWS; y++) {
        int filerow = y + e->rowoff;
        if (filerow >= e->nlines) {
            vga_fill_row(y, VGA_NORM);
            ED_VGA[y * ED_COLS] = (unsigned short)'~' | VGA_NORM;
        } else {
            EdLine *l = &e->lines[filerow];
            int len = (int)l->len;
            if (len > ED_COLS) len = ED_COLS;
            vga_write_row(y, l->data, len, VGA_NORM);
        }
    }

    /* Barra de estado (fila 23) */
    vga_fill_row(23, VGA_STAT);
    int sc = 0;
    sc = vga_puts(23, sc, " ", VGA_STAT);
    const char *fn = e->filename[0] ? e->filename : "sin nombre";
    while (*fn && sc < ED_COLS - 14)
        ED_VGA[23 * ED_COLS + sc++] = (unsigned short)(unsigned char)*fn++ | VGA_STAT;
    if (e->dirty) sc = vga_puts(23, sc, " [+]", VGA_STAT);

    /* Posición derecha: " línea:col " */
    /* Construir string de posición */
    char pos[20]; int pc = 0;
    pos[pc++] = ' ';
    char ns[12]; int nl2;
    uint_str(ns, (unsigned int)(e->cy + 1), &nl2);
    for (int i = 0; i < nl2; i++) pos[pc++] = ns[i];
    pos[pc++] = ':';
    uint_str(ns, (unsigned int)(e->cx + 1), &nl2);
    for (int i = 0; i < nl2; i++) pos[pc++] = ns[i];
    pos[pc++] = ' '; pos[pc] = '\0';
    int pcol = ED_COLS - pc;
    if (pcol > sc) vga_puts(23, pcol, pos, VGA_STAT);
    (void)vga_putint; /* suprimir warning de no-uso */

    /* Barra de pistas (fila 24) */
    vga_fill_row(24, VGA_HINT);
    const char *hint = e->statusmsg[0]
        ? e->statusmsg
        : "  Ctrl+S guardar  Ctrl+Q salir  Ctrl+Z deshacer";
    vga_puts(24, 0, hint, VGA_HINT);

    /* Cursor hardware */
    int cr = e->cy - e->rowoff;
    int cc = e->cx < ED_COLS ? e->cx : ED_COLS - 1;
    vga_cursor(cr, cc);
}

/* ── Procesamiento de teclas ─────────────────────────────*/

static void ed_process(EdState *e, unsigned char c) {
    e->statusmsg[0] = '\0';

    /* Ctrl+Q: salir */
    if (c == CTRL_Q) {
        if (e->dirty && e->quit_confirm > 0) {
            k_strncpy(e->statusmsg,
                "  Cambios sin guardar. Ctrl+Q otra vez para salir.", 79);
            e->quit_confirm--;
        } else {
            e->should_quit = 1;
        }
        return;
    }

    /* Ctrl+S: guardar */
    if (c == CTRL_S) { ed_save(e); return; }

    /* Ctrl+Z: deshacer */
    if (c == CTRL_Z) { ed_snap_pop(e); return; }

    /* Navegación */
    if (c == KEY_UP)    { e->cy--; ed_clamp(e); return; }
    if (c == KEY_DOWN)  { e->cy++; ed_clamp(e); return; }
    if (c == KEY_LEFT) {
        if (e->cx > 0) e->cx--;
        else if (e->cy > 0) { e->cy--; e->cx = (int)e->lines[e->cy].len; }
        return;
    }
    if (c == KEY_RIGHT) {
        if (e->cy < e->nlines && e->cx < (int)e->lines[e->cy].len) e->cx++;
        else if (e->cy < e->nlines - 1) { e->cy++; e->cx = 0; }
        return;
    }
    if (c == KEY_HOME) { e->cx = 0; return; }
    if (c == KEY_END)  {
        if (e->cy < e->nlines) e->cx = (int)e->lines[e->cy].len;
        return;
    }
    if (c == KEY_PGUP) { e->cy -= ED_TEXT_ROWS; ed_clamp(e); return; }
    if (c == KEY_PGDN) { e->cy += ED_TEXT_ROWS; ed_clamp(e); return; }

    /* Edición */
    if (c == '\b' || c == 127) { ed_snap_push(e); ed_delete_back(e); return; }
    if (c == KEY_DEL)           { ed_snap_push(e); ed_delete_fwd(e);  return; }
    if (c == '\r' || c == '\n') { ed_snap_push(e); ed_insert_newline(e); return; }
    if (c == '\t') {
        ed_snap_push(e);
        for (int i = 0; i < 4; i++) ed_insert_char(e, ' ');
        return;
    }

    /* Carácter imprimible (incluye CP437 ≥0x20) */
    if (c >= 32) { ed_snap_push(e); ed_insert_char(e, (char)c); }
}

/* ── API pública ─────────────────────────────────────────*/

int keditor_open(kzeros_mount_t *fs, const char *path) {
    EdState e;
    memset(&e, 0, sizeof(e));
    e.fs = fs;
    e.quit_confirm = 1;
    k_strncpy(e.filename, path, 255);

    /* Reservar array inicial de líneas */
    e.lines_cap = 16;
    e.lines = (EdLine *)kmalloc((unsigned int)e.lines_cap * sizeof(EdLine));
    if (!e.lines) return -1;

    if (ed_load(&e, path) < 0) {
        kfree(e.lines);
        return -1;
    }

    /* Limpiar pantalla VGA */
    for (int i = 0; i < ED_ROWS * ED_COLS; i++)
        ED_VGA[i] = (unsigned short)' ' | VGA_NORM;

    while (!e.should_quit) {
        ed_draw(&e);
        unsigned char c = (unsigned char)input_readchar();
        ed_process(&e, c);
    }

    /* Restaurar consola del kernel */
    console_force_redraw();

    /* Liberar memoria */
    for (int i = 0; i < e.nlines; i++) kfree(e.lines[i].data);
    kfree(e.lines);
    for (int i = 0; i < e.undo_count; i++) kfree(e.undo[i].text);

    return 0;
}
