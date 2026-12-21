/*
 * kshell.c — Shell del kernel Z.E.R.O.S
 *
 * Port de shell.c sin dependencias POSIX:
 *   - readline  → readline_kernel() con input_readchar()
 *   - vfs_*     → kzeros_*
 *   - printf    → console_print / console_print_uint / console_print_hex
 *   - strtok    → k_strtok
 *   - fork/exec → no disponible (todos los comandos son built-ins)
 */

#include "kshell.h"
#include "kzeros.h"
#include "keditor.h"
#include "console.h"
#include "input.h"
#include "kstring.h"
#include "arch/x86/io.h"

#define MAX_LINE  256
#define MAX_ARGS   32

/* ── Historial de comandos ───────────────────────────────*/
#define KHIST_MAX 20

static char khist[KHIST_MAX][MAX_LINE];
static int  khist_count = 0;  /* entradas guardadas (máx KHIST_MAX) */
static int  khist_head  = 0;  /* siguiente slot de escritura (circular) */

static void khist_push(const char *line) {
    if (!line[0]) return;
    if (khist_count > 0) {
        int last = (khist_head - 1 + KHIST_MAX) % KHIST_MAX;
        if (k_strcmp(khist[last], line) == 0) return;  /* no duplicar */
    }
    k_strncpy(khist[khist_head], line, MAX_LINE - 1);
    khist[khist_head][MAX_LINE - 1] = '\0';
    khist_head = (khist_head + 1) % KHIST_MAX;
    if (khist_count < KHIST_MAX) khist_count++;
}

static const char *khist_get(int idx) {
    /* idx=0: más reciente, idx=1: anterior, etc. */
    if (idx < 0 || idx >= khist_count) return 0;
    int slot = (khist_head - 1 - idx + KHIST_MAX * 2) % KHIST_MAX;
    return khist[slot];
}

/* ── Lectura de línea con echo, backspace e historial ────*/

static unsigned int line_set(char *buf, unsigned int size, const char *src) {
    unsigned int pos = 0;
    while (src[pos] && pos < size - 1) {
        buf[pos] = src[pos];
        char s[2] = {src[pos], 0};
        console_print(s);
        pos++;
    }
    return pos;
}

static void readline_kernel(const char *prompt, char *buf, unsigned int size,
                             kzeros_mount_t *fs) {
    console_print(prompt);
    unsigned int len      = 0;   /* caracteres en buf        */
    unsigned int cur      = 0;   /* posición del cursor      */
    int          hist_pos = -1;
    char         draft[MAX_LINE];
    draft[0] = '\0';

    for (;;) {
        unsigned char c = (unsigned char)input_readchar();

        /* Scroll */
        if (c == 0x01) { console_scroll_up(12);  continue; }
        if (c == 0x02) { console_scroll_down(12); continue; }

        /* ↑ — comando anterior */
        if (c == 0x03) {
            int next = hist_pos + 1;
            if (next >= khist_count) continue;
            if (hist_pos == -1) { k_strncpy(draft, buf, len); draft[len] = '\0'; }
            hist_pos = next;
            for (unsigned int i = cur; i < len; i++) { char s[2]={buf[i],0}; console_print(s); }
            for (unsigned int i = 0; i < len; i++) console_print("\b \b");
            len = line_set(buf, size, khist_get(hist_pos));
            cur = len;
            continue;
        }

        /* ↓ — comando más reciente / borrador */
        if (c == 0x04) {
            if (hist_pos == -1) continue;
            for (unsigned int i = cur; i < len; i++) { char s[2]={buf[i],0}; console_print(s); }
            for (unsigned int i = 0; i < len; i++) console_print("\b \b");
            hist_pos--;
            if (hist_pos == -1) { len = 0; cur = 0; }
            else { len = line_set(buf, size, khist_get(hist_pos)); cur = len; }
            continue;
        }

        /* Supr — borrar carácter bajo el cursor */
        if (c == 0x07 && cur < len) {
            console_snap_bottom();
            hist_pos = -1;
            len--;
            for (unsigned int i = cur; i < len; i++) buf[i] = buf[i+1];
            for (unsigned int i = cur; i < len; i++) { char s[2]={buf[i],0}; console_print(s); }
            console_print(" ");
            for (unsigned int i = cur; i <= len; i++) console_print("\b");
            continue;
        }

        /* ← */
        if (c == 0x05) {
            if (cur > 0) { cur--; console_snap_bottom(); console_print("\b"); }
            continue;
        }

        /* → */
        if (c == 0x06) {
            if (cur < len) {
                console_snap_bottom();
                char s[2] = {buf[cur], 0}; console_print(s);
                cur++;
            }
            continue;
        }

        /* Tab — autocompletar */
        if (c == '\t') {
            /* Palabra parcial: desde el último espacio hasta cur */
            unsigned int wstart = cur;
            while (wstart > 0 && buf[wstart-1] != ' ') wstart--;
            char partial[MAX_LINE];
            unsigned int plen = cur - wstart;
            k_strncpy(partial, buf + wstart, plen);
            partial[plen] = '\0';

            /* ¿Posición de comando? (nada no-espacio antes) */
            int is_cmd = 1;
            for (unsigned int i = 0; i < wstart; i++)
                if (buf[i] != ' ') { is_cmd = 0; break; }

            /* Recolectar coincidencias */
#define TAB_MAX 32
            static char tab_m[TAB_MAX][ZEROS_NAME_MAX + 2];
            int nm = 0;
            if (is_cmd) {
                char bin_partial[MAX_LINE];
                k_strncpy(bin_partial, "/bin/", 6);
                k_strncat(bin_partial, partial, MAX_LINE - 6);
                nm = kzeros_path_complete(fs, bin_partial, tab_m, TAB_MAX);
                /* Quitar prefijo "/bin/" (5 chars) de cada resultado */
                int out = 0;
                for (int i = 0; i < nm; i++) {
                    unsigned int rlen = k_strlen(tab_m[i]);
                    if (rlen <= 5) continue;
                    unsigned int j;
                    for (j = 0; j + 5 < rlen; j++) tab_m[i][j] = tab_m[i][j + 5];
                    tab_m[i][j] = '\0';
                    if (out != i) k_strncpy(tab_m[out], tab_m[i], ZEROS_NAME_MAX + 1);
                    out++;
                }
                nm = out;
            } else {
                nm = kzeros_path_complete(fs, partial, tab_m, TAB_MAX);
            }

            if (nm == 1) {
                /* Único match: reemplazar palabra parcial */
                console_snap_bottom();
                /* Borrar plen chars antes del cursor */
                for (unsigned int k = 0; k < plen; k++) console_print("\b");
                cur -= plen; len -= plen;
                for (unsigned int k = cur; k < len; k++) buf[k] = buf[k + plen];
                for (unsigned int k = cur; k < len; k++) { char s[2]={buf[k],0}; console_print(s); }
                for (unsigned int k = 0; k < plen; k++) console_print(" ");
                for (unsigned int k = 0; k < len - cur + plen; k++) console_print("\b");
                /* Insertar match (+ espacio si no es directorio) */
                unsigned int mlen = k_strlen(tab_m[0]);
                unsigned int add  = (tab_m[0][mlen > 0 ? mlen-1 : 0] != '/') ? 1 : 0;
                for (unsigned int mi = 0; mi < mlen + add && len < size - 1; mi++) {
                    char mc = (mi < mlen) ? tab_m[0][mi] : ' ';
                    for (unsigned int k = len; k > cur; k--) buf[k] = buf[k-1];
                    buf[cur] = mc; len++;
                    { char s[2] = {mc, 0}; console_print(s); }
                    for (unsigned int k = cur+1; k < len; k++) { char s[2]={buf[k],0}; console_print(s); }
                    for (unsigned int k = cur+1; k < len; k++) console_print("\b");
                    cur++;
                }
            } else if (nm > 1) {
                /* Calcular prefijo común entre todos los matches */
                unsigned int common = k_strlen(tab_m[0]);
                for (int i = 1; i < nm; i++) {
                    unsigned int j = 0;
                    while (j < common && tab_m[0][j] == tab_m[i][j]) j++;
                    common = j;
                }
                if (common > plen) {
                    /* Hay prefijo común más largo: completar hasta él */
                    console_snap_bottom();
                    for (unsigned int k = 0; k < plen; k++) console_print("\b");
                    cur -= plen; len -= plen;
                    for (unsigned int k = cur; k < len; k++) buf[k] = buf[k + plen];
                    for (unsigned int k = cur; k < len; k++) { char s[2]={buf[k],0}; console_print(s); }
                    for (unsigned int k = 0; k < plen; k++) console_print(" ");
                    for (unsigned int k = 0; k < len - cur + plen; k++) console_print("\b");
                    for (unsigned int mi = 0; mi < common && len < size - 1; mi++) {
                        char mc = tab_m[0][mi];
                        for (unsigned int k = len; k > cur; k--) buf[k] = buf[k-1];
                        buf[cur] = mc; len++;
                        { char s[2] = {mc, 0}; console_print(s); }
                        for (unsigned int k = cur+1; k < len; k++) { char s[2]={buf[k],0}; console_print(s); }
                        for (unsigned int k = cur+1; k < len; k++) console_print("\b");
                        cur++;
                    }
                } else {
                    /* Sin prefijo nuevo: mostrar lista y redibujar */
                    for (unsigned int k = cur; k < len; k++) { char s[2]={buf[k],0}; console_print(s); }
                    console_print("\n");
                    for (int i = 0; i < nm; i++) { console_print(tab_m[i]); console_print("  "); }
                    console_print("\n");
                    console_print(prompt);
                    for (unsigned int k = 0; k < len; k++) { char s[2]={buf[k],0}; console_print(s); }
                    for (unsigned int k = cur; k < len; k++) console_print("\b");
                }
            }
            continue;
        }

        /* Enter */
        if (c == '\n' || c == '\r') {
            for (unsigned int i = cur; i < len; i++) { char s[2]={buf[i],0}; console_print(s); }
            console_snap_bottom();
            console_print("\n");
            break;
        }

        /* Backspace */
        if ((c == '\b' || c == 127) && cur > 0) {
            console_snap_bottom();
            hist_pos = -1;
            cur--; len--;
            for (unsigned int i = cur; i < len; i++) buf[i] = buf[i+1];
            console_print("\b");
            for (unsigned int i = cur; i < len; i++) { char s[2]={buf[i],0}; console_print(s); }
            console_print(" ");
            for (unsigned int i = cur; i <= len; i++) console_print("\b");
            continue;
        }

        /* Carácter normal — insertar en cur */
        if (c >= 32 && len < size - 1) {
            console_snap_bottom();
            hist_pos = -1;
            for (unsigned int i = len; i > cur; i--) buf[i] = buf[i-1];
            buf[cur] = (char)c;
            len++;
            { char s[2] = {(char)c, 0}; console_print(s); }
            for (unsigned int i = cur + 1; i < len; i++) { char s[2]={buf[i],0}; console_print(s); }
            for (unsigned int i = cur + 1; i < len; i++) console_print("\b");
            cur++;
            continue;
        }
    }
    buf[len] = '\0';
}

/* ── Parser ──────────────────────────────────────────────*/

static int parse(char *line, char **args) {
    int count = 0;
    char *tok = k_strtok(line, " \t");
    while (tok && count < MAX_ARGS - 1) {
        args[count++] = tok;
        tok = k_strtok(0, " \t");
    }
    args[count] = NULL;
    return count;
}

/* ── Built-ins ───────────────────────────────────────────*/

static void cmd_help(void) {
    console_print("\n  Z.E.R.O.S Shell\n");
    console_print("  cd [path]             Cambia directorio\n");
    console_print("  ls [path]             Lista directorio\n");
    console_print("  mkdir <path>          Crea directorio\n");
    console_print("  touch <path>          Crea archivo\n");
    console_print("  cat   <path>          Muestra archivo\n");
    console_print("  write <path> <texto>  Escribe en archivo\n");
    console_print("  rm    <path>          Elimina\n");
    console_print("  stat  <path>          Info del archivo\n");
    console_print("  edit  <path>          Editor de texto (nano)\n");
    console_print("  clear                 Limpia pantalla\n");
    console_print("  shutdown              Apaga el sistema\n\n");
}

static void cmd_cd(kzeros_mount_t *fs, char **args) {
    const char *path = args[1] ? args[1] : "/";
    if (kzeros_cd(fs, path) < 0)
        console_print("cd: no encontrado\n");
}

static void cmd_ls(kzeros_mount_t *fs, char **args) {
    if (kzeros_ls(fs, args[1]) < 0)
        console_print("ls: error\n");
}

static void cmd_mkdir(kzeros_mount_t *fs, char **args) {
    if (!args[1]) { console_print("uso: mkdir <path>\n"); return; }
    if (kzeros_mkdir(fs, args[1]) < 0)
        console_print("mkdir: error\n");
}

static void cmd_touch(kzeros_mount_t *fs, char **args) {
    if (!args[1]) { console_print("uso: touch <path>\n"); return; }
    if (kzeros_touch(fs, args[1]) < 0)
        console_print("touch: error\n");
}

static void cmd_cat(kzeros_mount_t *fs, char **args) {
    if (!args[1]) { console_print("uso: cat <path>\n"); return; }
    if (kzeros_cat(fs, args[1]) < 0)
        console_print("cat: no encontrado\n");
    else
        console_print("\n");
}

static void cmd_write(kzeros_mount_t *fs, char **args) {
    if (!args[1] || !args[2]) { console_print("uso: write <path> <texto>\n"); return; }
    static char content[4096];
    content[0] = '\0';
    for (int i = 2; args[i]; i++) {
        if (i > 2) k_strncat(content, " ", sizeof(content) - k_strlen(content) - 1);
        k_strncat(content, args[i], sizeof(content) - k_strlen(content) - 1);
    }
    if (kzeros_write_file(fs, args[1], content, (unsigned int)k_strlen(content)) < 0)
        console_print("write: error\n");
}

static void cmd_rm(kzeros_mount_t *fs, char **args) {
    if (!args[1]) { console_print("uso: rm <path>\n"); return; }
    if (kzeros_rm(fs, args[1]) < 0)
        console_print("rm: error (¿directorio no vacío?)\n");
}

static void cmd_edit(kzeros_mount_t *fs, char **args) {
    if (!args[1]) { console_print("uso: edit <path>\n"); return; }
    if (keditor_open(fs, args[1]) < 0)
        console_print("edit: error al abrir el archivo\n");
}

static void cmd_stat(kzeros_mount_t *fs, char **args) {
    if (!args[1]) { console_print("uso: stat <path>\n"); return; }
    zeros_inode inode;
    if (kzeros_getattr(fs, args[1], &inode) < 0) {
        console_print("stat: no encontrado\n");
        return;
    }
    console_print("  tipo: ");
    console_print(ZEROS_IS_DIR(inode.mode) ? "directorio\n" : "archivo\n");
    console_print("  size: ");
    console_print_uint((unsigned int)inode.size);
    console_print(" bytes\n");
    console_print("  modo: ");
    console_print_hex(inode.mode);
    console_print("\n");
}

/* ── REPL ────────────────────────────────────────────────*/

void kshell_run(void) {
    kzeros_mount_t *fs = kzeros_open();
    if (!fs) {
        console_print("  [FS] Error al montar disco ZEROS\n");
        for (;;) __asm__ volatile("hlt");
    }
    console_print("  [OK] Disco ZEROS montado\n");
    console_print("  Escribe 'help' para ver los comandos.\n\n");

    char  line[MAX_LINE];
    char  prompt[72];
    char *args[MAX_ARGS];

    for (;;) {
        prompt[0] = '\0';
        k_strncat(prompt, "ZEROS:", sizeof(prompt) - 1);
        k_strncat(prompt, kzeros_pwd(fs), sizeof(prompt) - k_strlen(prompt) - 1);
        k_strncat(prompt, "> ", sizeof(prompt) - k_strlen(prompt) - 1);

        readline_kernel(prompt, line, sizeof(line), fs);
        if (!line[0]) continue;
        khist_push(line);

        int n = parse(line, args);
        if (n == 0) continue;

        if      (k_strcmp(args[0], "help")     == 0) cmd_help();
        else if (k_strcmp(args[0], "history")  == 0) {
            for (int i = khist_count - 1; i >= 0; i--) {
                console_print_uint((unsigned int)(khist_count - i));
                console_print("  ");
                console_print(khist_get(i));
                console_print("\n");
            }
        }
        else if (k_strcmp(args[0], "clear")    == 0) console_clear();
        else if (k_strcmp(args[0], "cd")       == 0) cmd_cd(fs, args);
        else if (k_strcmp(args[0], "ls")       == 0) cmd_ls(fs, args);
        else if (k_strcmp(args[0], "mkdir")    == 0) cmd_mkdir(fs, args);
        else if (k_strcmp(args[0], "touch")    == 0) cmd_touch(fs, args);
        else if (k_strcmp(args[0], "cat")      == 0) cmd_cat(fs, args);
        else if (k_strcmp(args[0], "write")    == 0) cmd_write(fs, args);
        else if (k_strcmp(args[0], "rm")       == 0) cmd_rm(fs, args);
        else if (k_strcmp(args[0], "stat")     == 0) cmd_stat(fs, args);
        else if (k_strcmp(args[0], "edit")     == 0) cmd_edit(fs, args);
        else if (k_strcmp(args[0], "shutdown") == 0) {
            console_print("Apagando...\n");
            kzeros_close(fs);
            __asm__ volatile("cli");
            /* ACPI S5 (soft-off) — VirtualBox: PM1a_CNT en 0x4004 */
            outw(0x4004, 0x3400);
            /* Fallback: QEMU */
            outw(0x0604, 0x2000);
            for (;;) __asm__ volatile("hlt");
        }
        else {
            console_print(args[0]);
            console_print(": comando no encontrado\n");
        }
    }
}
