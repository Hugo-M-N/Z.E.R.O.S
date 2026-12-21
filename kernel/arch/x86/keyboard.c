/*
 * keyboard.c (x86) — Driver PS/2 para teclado, layout ES
 *
 * El teclado PS/2 envía scancodes (set 1) por el puerto 0x60.
 * Bit 7 = 1 → tecla soltada. Teclas extendidas van precedidas de 0xE0.
 */

#include "keyboard.h"
#include "idt.h"
#include "pic.h"

#define KBD_DATA 0x60

/* ── Tablas scancode → ASCII, layout ES (teclado español) ─────────────
 * Caracteres no-ASCII usan CP437 (página de código VGA):
 *   ñ=0xA4  Ñ=0xA5  ç=0x87  Ç=0x80 */

static const char sc_normal[128] = {
/*00*/  0,   27, '1','2','3','4','5','6','7','8','9','0','\'',(char)0xAD,'\b','\t',
/*10*/ 'q', 'w','e','r','t','y','u','i','o','p','`', '+', '\n',  0,  'a', 's',
/*20*/ 'd', 'f','g','h','j','k','l',(char)0xA4,  0,(char)0xA7,  0,(char)0x87,'z','x','c','v',
/*30*/ 'b', 'n','m',',','.', '-',  0, '*',  0, ' ',  0,   0,   0,  0,  0,  0,
/*40*/   0,   0,  0,  0,  0,  0,  0, '7','8','9','-','4','5','6','+','1',
/*50*/ '2', '3','0','.',  0,  0, '<',  0,  0,  0,  0,  0,  0,  0,  0,  0,
/*60*/   0,   0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
/*70*/   0,   0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
};

static const char sc_shift[128] = {
/*00*/  0,   27, '!',(char)0x22,(char)0xFA,'$','%','&','/','(',')','=', '?',(char)0xA8,'\b','\t',
/*10*/ 'Q', 'W','E','R','T','Y','U','I','O','P', '^','*', '\n',  0,  'A', 'S',
/*20*/ 'D', 'F','G','H','J','K','L',(char)0xA5,  0,(char)0xA6,  0,(char)0x80,'Z','X','C','V',
/*30*/ 'B', 'N','M',';',':','_',   0, '*',  0, ' ',  0,   0,   0,  0,  0,  0,
/*40*/   0,   0,  0,  0,  0,  0,  0, '7','8','9','-','4','5','6','+','1',
/*50*/ '2', '3','0','.',  0,  0, '>',  0,  0,  0,  0,  0,  0,  0,  0,  0,
/*60*/   0,   0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
/*70*/   0,   0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
};

/* AltGr (E0+0x38) — símbolos teclado español ISO:
 *   AltGr+1=|  2=@  3=#  4=~  6=¬  `=[  +=]  ´={  ç=}  <=\  º=\ */
static const char sc_altgr[128] = {
/*00*/  0,   0,  '|','@','#','~',  0,(char)0xAA,  0,  0,  0,  0,  0,  0,  0,  0,
/*10*/  0,   0,   0,  0,  0,  0,  0,   0,   0,  0, '[',']',  0,  0,  0,  0,
/*20*/  0,   0,   0,  0,  0,  0,  0,   0,  '{','\\',  0, '}',  0,  0,  0,  0,
/*30*/  0,   0,   0,  0,  0,  0,  0,   0,   0,  0,  0,  0,   0,  0,  0,  0,
/*40*/  0,   0,   0,  0,  0,  0,  0,   0,   0,  0,  0,  0,   0,  0,  0,  0,
/*50*/  0,   0,   0,  0,  0,  0,'\\',  0,   0,  0,  0,  0,   0,  0,  0,  0,
/*60*/  0,   0,   0,  0,  0,  0,  0,   0,   0,  0,  0,  0,   0,  0,  0,  0,
/*70*/  0,   0,   0,  0,  0,  0,  0,   0,   0,  0,  0,  0,   0,  0,  0,  0,
};

/* ── Buffer circular ─────────────────────────────────────*/
#define BUF_SIZE 256
static unsigned char buf[BUF_SIZE];
static unsigned int  head = 0;
static unsigned int  tail = 0;

static int shift_down  = 0;
static int altgr_down  = 0;
static int ctrl_down   = 0;
static int e0_prefix   = 0;
static int dead_state  = 0;   /* 0=ninguna  1=aguda(´)  2=diéresis(¨) */

/* CP437: vocales con acento agudo y diéresis */
static unsigned char apply_dead(int dead, char base) {
    if (dead == 1) {
        switch (base) {
            case 'a': return 0xA0; case 'e': return 0x82;
            case 'i': return 0xA1; case 'o': return 0xA2; case 'u': return 0xA3;
            case 'A': return 0xB5; case 'E': return 0x90;
            case 'I': return 0xD6; case 'O': return 0xE0; case 'U': return 0xE9;
        }
    } else {
        switch (base) {
            case 'a': return 0x84; case 'e': return 0x89;
            case 'i': return 0x8B; case 'o': return 0x94; case 'u': return 0x81;
            case 'A': return 0x8E; case 'E': return 0xD4;
            case 'I': return 0xD7; case 'O': return 0x99; case 'U': return 0x9A;
        }
    }
    return 0;
}

static void buf_push(unsigned char c) {
    unsigned int next = (tail + 1) & (BUF_SIZE - 1);
    if (next != head) {
        buf[tail] = c;
        tail = next;
    }
}

/* ── Handler IRQ1 ────────────────────────────────────────*/

static void kbd_handler(struct registers *r) {
    (void)r;
    unsigned char sc = 0;
    __asm__ volatile("inb %1, %0" : "=a"(sc) : "Nd"((unsigned short)KBD_DATA));

    if (sc == 0xE0) { e0_prefix = 1; return; }

    if (sc & 0x80) {
        unsigned char key = sc & 0x7F;
        if (!e0_prefix && (key == 0x2A || key == 0x36)) shift_down = 0;
        if (!e0_prefix &&  key == 0x1D)                  ctrl_down  = 0;
        if ( e0_prefix &&  key == 0x38)                  altgr_down = 0;
        if ( e0_prefix &&  key == 0x1D)                  ctrl_down  = 0;
        e0_prefix = 0;
        return;
    }

    if (e0_prefix) {
        e0_prefix = 0;
        if      (sc == 0x38) altgr_down = 1;           /* AltGr pulsado       */
        else if (sc == 0x1D) ctrl_down  = 1;           /* Ctrl derecho        */
        else if (sc == 0x48) buf_push(0x03);            /* ↑                   */
        else if (sc == 0x50) buf_push(0x04);            /* ↓                   */
        else if (sc == 0x4B) buf_push(0x05);            /* ←                   */
        else if (sc == 0x4D) buf_push(0x06);            /* →                   */
        else if (sc == 0x53) buf_push(0x07);            /* Supr                */
        else if (sc == 0x47) buf_push(0x0B);            /* Inicio              */
        else if (sc == 0x4F) buf_push(0x0C);            /* Fin                 */
        else if (sc == 0x49) buf_push(0x01);            /* RePág               */
        else if (sc == 0x51) buf_push(0x02);            /* AvPág               */
        return;
    }

    /* Tecla pulsada */
    if (sc == 0x2A || sc == 0x36) { shift_down = 1; return; }
    if (sc == 0x1D) { ctrl_down = 1; return; }
    if (sc == 0x38) return;
    if (sc == 0x3A) return;

    /* Ctrl+letra: enviar código de control (solo >0x07 para no colisionar con sentinales) */
    if (ctrl_down) {
        dead_state = 0;
        char base = sc_normal[sc];
        if (base >= 'a' && base <= 'z') {
            unsigned char code = (unsigned char)(base & 0x1F);
            if (code > 0x07) buf_push(code);
        }
        return;
    }

    /* Dead key ´/¨ (sc 0x28 sin AltGr; con AltGr produce '{') */
    if (sc == 0x28 && !altgr_down) {
        dead_state = shift_down ? 2 : 1;
        return;
    }

    char c = altgr_down ? sc_altgr[sc]
           : shift_down ? sc_shift[sc]
           :               sc_normal[sc];
    if (c) {
        if (dead_state) {
            unsigned char combined = apply_dead(dead_state, c);
            dead_state = 0;
            buf_push(combined ? combined : (unsigned char)c);
        } else {
            buf_push((unsigned char)c);
        }
    }
}

/* ── API pública ─────────────────────────────────────────*/

void keyboard_init(void) {
    irq_install_handler(1, kbd_handler);
    pic_unmask(1);
}

int keyboard_getchar(void) {
    if (head == tail) return -1;
    unsigned char c = buf[head];
    head = (head + 1) & (BUF_SIZE - 1);
    return (int)c;
}
