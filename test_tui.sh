#!/bin/bash
# test_tui.sh — aceptación de la TUI vía pty (script(1)), entrada escalonada
cd "$(dirname "$0")"
FAILS=0; PASS=0
has() { if echo "$3" | grep -aqF -- "$2"; then PASS=$((PASS+1)); echo "  [OK]   $1"; else FAILS=$((FAILS+1)); echo "  [FALLO] $1 — falta '$2'"; fi; }
nohas() { if echo "$3" | grep -aqF -- "$2"; then FAILS=$((FAILS+1)); echo "  [FALLO] $1 — '$2' no debería estar"; else PASS=$((PASS+1)); echo "  [OK]   $1"; fi; }

S="$PWD/shell/zeros --tui"
export TERM=linux
export LANG=C.UTF-8
export ZEROS_NO_FUSE=1   # TUI en modo host, sin FUSE que interfiera

tui() {  # tui <orden> <teclas extra>
    local cmd="$1"; shift
    { sleep 2; printf '%b\n' "$cmd"; for k in "$@"; do sleep 1; printf '%b' "$k"; done; sleep 2; } |
    timeout 22 script -qec "$S" /dev/null 2>&1
}

echo "=== TUI vía pty ==="

# T1 — arranque: render automático sin pulsar tecla
O=$(tui "exit")
has "T1: render automático al arrancar" "Z.E.R.O.S" "$O"
has "T1: barra de estado" "libre" "$O"

# T2 — comando y scrollback
O=$(tui "echo hola-tui")
has "T2: echo ejecutado" "hola-tui" "$O"
has "T2: comando en scrollback" "ZEROS:/> echo hola-tui" "$O"

# T3 — Ctrl+C limpia la línea (se teclea a medias SIN Enter)
O=$(tui "" "parcial" "\x03" "echo fin-ctrlc\n")
has "T3: Ctrl+C avisa" "Ctrl+C — línea limpia" "$O"
has "T3: la shell sigue viva y funciona" "fin-ctrlc" "$O"

# T4 — ↑↑ recupera 'echo marcador-uno'; X añadida al final prueba el cursor
O=$(tui "echo marcador-uno\n" "echo marcador-dos\n" "\x1b[A\x1b[AX\r")
has "T4: ↑↑ recuperó del historial" "marcador-unoX" "$O"

# T5 — Tab completa builtins
O=$(tui "gre\t\r")
has "T5: Tab completó grep" "uso: grep" "$O"

# T6 — F2 toggle: tras ocultar la sidebar el terminal se reencuadra y sigue vivo
O=$(tui "echo antes-f2\n" "\x1b[OR" "echo despues-f2\n")
has "T6: F2 no rompe la shell" "despues-f2" "$O"

# T7 — indicador de scroll (↑N en la esquina tras RePág)
O=$(tui "help\n" "\x1b[5~")
has "T7: indicador de scroll visible" "↑" "$O"

# T8 — PERSISTENCIA: lo creado en la TUI debe sobrevivir a la sesión
# (bug real: los builtins corrían en un hijo y el flush del padre pisaba
#  sus cambios — un mkdir quedó huérfano)
./fs/zeros_format /tmp/zeros-tui-persist.img 2M > /dev/null
echo "mkdir /marca-tui\ntouch /marca-tui/prueba.txt\n" | timeout 22 script -qec "$S /tmp/zeros-tui-persist.img" /dev/null > /dev/null 2>&1
O=$(printf 'ls /\nexit\n' | env ZEROS_NO_FUSE=1 "$PWD/shell/zeros" /tmp/zeros-tui-persist.img 2>&1)
has "T8: mkdir de la TUI persiste en el disco" "marca-tui" "$O"

echo
echo ">>> $PASS pasan, $FAILS fallan"
exit $([ $FAILS -eq 0 ] && echo 0 || echo 1)
