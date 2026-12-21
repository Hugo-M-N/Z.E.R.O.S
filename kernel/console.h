#pragma once

/* Interfaz de consola independiente de la arquitectura.
 * x86  → arch/x86/console.c  usa el buffer VGA (0xB8000)
 * ARM  → arch/arm/console.c  usará el UART (PL011 en RPi)
 */
void console_clear(void);
void console_print    (const char *s);
void console_print_hex(unsigned int n);
void console_print_uint(unsigned int n);
void console_print_buf (const char *buf, unsigned int len);

/* Scroll del historial — llamar desde el driver de teclado */
void console_scroll_up  (int lines);
void console_scroll_down(int lines);
void console_snap_bottom(void);   /* volver al final (al escribir) */
void console_force_redraw(void);  /* redibujar VGA desde el historial (tras editor) */
