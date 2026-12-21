/*
 * console.c (x86) — Driver VGA con historial de scroll
 *
 * Mantiene un buffer circular de HIST_ROWS filas. El VGA muestra
 * siempre una ventana de VGA_HEIGHT filas. scroll_off controla
 * cuántas filas por encima del fondo se está mirando (0 = live).
 *
 * console_scroll_up / console_scroll_down: desplazar la vista
 * console_snap_bottom: volver al fondo (llamar antes de escribir)
 */

#include "../../console.h"

#define VGA_WIDTH  80
#define VGA_HEIGHT 25
#define VGA_COLOR  0x0A       /* verde brillante sobre negro */
#define HIST_ROWS  300        /* filas de historial (~300 * 80 = 24 KB) */

static volatile unsigned short *const VGA_BUF =
    (volatile unsigned short *)0xB8000;

/* ── Historial circular ──────────────────────────────────*/
static char hist[HIST_ROWS][VGA_WIDTH]; /* solo caracteres, color fijo */
static int  hist_start = 0;   /* índice de la fila más antigua */
static int  hist_len   = 0;   /* filas válidas (0 al inicio) */
static int  scroll_off = 0;   /* filas por encima del fondo (0=live) */
static int  cur_col    = 0;   /* columna del cursor en la fila actual */

/* ── Cursor hardware VGA ─────────────────────────────────*/
#define VGA_CTRL 0x3D4
#define VGA_DATA 0x3D5

static void outb_con(unsigned short port, unsigned char val) {
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}

static void cursor_update(void) {
    unsigned int pos;
    if (scroll_off > 0) {
        pos = VGA_HEIGHT * VGA_WIDTH;   /* fuera de pantalla: ocultar cursor */
    } else {
        int vr = (hist_len <= VGA_HEIGHT) ? (hist_len - 1) : (VGA_HEIGHT - 1);
        if (vr < 0) vr = 0;
        pos = (unsigned int)(vr * VGA_WIDTH + cur_col);
    }
    outb_con(VGA_CTRL, 0x0F); outb_con(VGA_DATA, (unsigned char)(pos & 0xFF));
    outb_con(VGA_CTRL, 0x0E); outb_con(VGA_DATA, (unsigned char)((pos >> 8) & 0xFF));
}

/* ── Renderizado ─────────────────────────────────────────*/
static void render_vga(void) {
    for (int y = 0; y < VGA_HEIGHT; y++) {
        int logical = (hist_len - VGA_HEIGHT - scroll_off) + y;
        if (logical < 0 || logical >= hist_len) {
            for (int x = 0; x < VGA_WIDTH; x++)
                VGA_BUF[y * VGA_WIDTH + x] =
                    (unsigned short)' ' | ((unsigned short)VGA_COLOR << 8);
        } else {
            int idx = (hist_start + logical) % HIST_ROWS;
            for (int x = 0; x < VGA_WIDTH; x++) {
                char ch = hist[idx][x];
                if (!ch) ch = ' ';
                VGA_BUF[y * VGA_WIDTH + x] =
                    (unsigned short)(unsigned char)ch | ((unsigned short)VGA_COLOR << 8);
            }
        }
    }
}

/* ── Gestión del historial ───────────────────────────────*/
static void clear_last(void) {
    int last = (hist_start + hist_len - 1) % HIST_ROWS;
    for (int i = 0; i < VGA_WIDTH; i++) hist[last][i] = ' ';
}

static void newline(void) {
    if (hist_len < HIST_ROWS) {
        hist_len++;
    } else {
        hist_start = (hist_start + 1) % HIST_ROWS;
    }
    clear_last();
    cur_col = 0;
    /* Solo re-renderizar cuando la pantalla ya está llena y hay que desplazar.
     * Mientras hay espacio libre, putchar escribe directo en VGA fila a fila. */
    if (scroll_off == 0 && hist_len > VGA_HEIGHT) render_vga();
}

/* ── putchar ─────────────────────────────────────────────*/
static void putchar(char c) {
    if (hist_len == 0) { hist_len = 1; clear_last(); }

    if (c == '\n') { newline(); return; }

    if (c == '\b') {
        if (cur_col > 0) cur_col--;
        return;
    }

    int last = (hist_start + hist_len - 1) % HIST_ROWS;
    hist[last][cur_col] = c;

    if (scroll_off == 0) {
        int vr = (hist_len <= VGA_HEIGHT) ? (hist_len - 1) : (VGA_HEIGHT - 1);
        VGA_BUF[vr * VGA_WIDTH + cur_col] =
            (unsigned short)(unsigned char)c | ((unsigned short)VGA_COLOR << 8);
    }

    if (++cur_col >= VGA_WIDTH) newline();
}

/* ── API pública ─────────────────────────────────────────*/

void console_clear(void) {
    hist_start = 0;
    hist_len   = 1;      /* empieza con una sola fila: texto crece de arriba a abajo */
    scroll_off = 0;
    cur_col    = 0;
    for (int x = 0; x < VGA_WIDTH; x++) hist[0][x] = ' ';
    for (int i = 0; i < VGA_WIDTH * VGA_HEIGHT; i++)
        VGA_BUF[i] = (unsigned short)' ' | ((unsigned short)VGA_COLOR << 8);
    cursor_update();
}

void console_print(const char *s) {
    while (*s) putchar(*s++);
    cursor_update();
}

void console_print_hex(unsigned int n) {
    console_print("0x");
    for (int i = 28; i >= 0; i -= 4) {
        unsigned char d = (n >> i) & 0xF;
        putchar(d < 10 ? '0' + d : 'A' + d - 10);
    }
    cursor_update();
}

void console_print_uint(unsigned int n) {
    if (n == 0) { putchar('0'); cursor_update(); return; }
    char buf[12];
    int i = 0;
    while (n) { buf[i++] = '0' + (n % 10); n /= 10; }
    while (i--) putchar(buf[i]);
    cursor_update();
}

void console_print_buf(const char *buf, unsigned int len) {
    for (unsigned int i = 0; i < len; i++) putchar(buf[i]);
    cursor_update();
}

void console_scroll_up(int lines) {
    int max_off = (hist_len > VGA_HEIGHT) ? (hist_len - VGA_HEIGHT) : 0;
    scroll_off += lines;
    if (scroll_off > max_off) scroll_off = max_off;
    render_vga();
    cursor_update();
}

void console_scroll_down(int lines) {
    scroll_off -= lines;
    if (scroll_off < 0) scroll_off = 0;
    render_vga();
    cursor_update();
}

void console_force_redraw(void) {
    render_vga();
    cursor_update();
}

void console_snap_bottom(void) {
    if (scroll_off != 0) {
        scroll_off = 0;
        render_vga();
        cursor_update();
    }
}
