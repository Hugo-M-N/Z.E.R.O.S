#!/bin/bash
# test_editor.sh — pruebas del editor vía pty (script(1)) con entrada escalonada
# El estado final se verifica leyendo el FICHERO GUARDADO:
# así probamos undo, búsqueda y guardado sin mirar ANSI.
cd "$(dirname "$0")"
FAILS=0; PASS=0
chk() { if [ "$2" = "$3" ]; then PASS=$((PASS+1)); echo "  [OK]   $1"; else FAILS=$((FAILS+1)); echo "  [FALLO] $1 — esperado '$2' actual '$3'"; fi; }
has() { if echo "$3" | grep -qF -- "$2"; then PASS=$((PASS+1)); echo "  [OK]   $1"; else FAILS=$((FAILS+1)); echo "  [FALLO] $1 — '$2' no está en '$3'"; fi; }

S="$PWD/shell/zeros"
SANDBOX=/tmp/zeros-editor-test
rm -rf "$SANDBOX"; mkdir -p "$SANDBOX"; cd "$SANDBOX"

# pty_run <orden_shell> <grupo_teclas...>
# Lanza la shell en un pty y alimenta las teclas por grupos con pausas
# (todo de golpe produce carreras entre readline y el editor).
pty_run() {
    local cmd="$1"; shift
    { sleep 2; printf '%s\n' "$cmd"; sleep 2;
      for k in "$@"; do printf '%b' "$k"; sleep 1; done;
      sleep 2; printf 'exit\n'; sleep 2; } |
    timeout 30 script -qec "$S" /dev/null > /dev/null 2>&1
}

echo "=== Editor vía pty ==="

# Test 1 — UNDO: escribir C, deshacer, escribir D → "ABD"
printf 'AB\n' > ed1.txt
pty_run "edit ed1.txt" '\x1b[FC' '\x1aD' '\x13\x11'
chk "undo (Ctrl+Z restaura y permite editar)" "ABD" "$(cat ed1.txt)"

# Test 2 — SEARCH adelante: Ctrl+F "objetivo" salta a la línea 3; X se inserta ahí
printf 'uno\ndos\nobjetivo aqui\n' > ed2.txt
pty_run "edit ed2.txt" '\x06objetivo\rX' '\x13\x11'
has "search salta a la línea del match" "Xobjetivo" "$(cat ed2.txt)"
if grep -q "Xuno\|Xdos" ed2.txt; then FAILS=$((FAILS+1)); echo "  [FALLO] X insertado en la línea equivocada"; else PASS=$((PASS+1)); echo "  [OK]   X solo en la línea del match"; fi

# Test 3 — desde línea 3, buscar y volver a la línea 1 con teclas
printf 'uno\ndos\nobjetivo aqui\n' > ed3.txt
pty_run "edit ed3.txt" '\x1b[B\x1b[B\x06u\x1b[Auno\rM' '\x13\x11'
has "navegación con búsqueda y flechas" "Muno" "$(cat ed3.txt)"

# Test 4 — SALIDA con confirmación: Ctrl+Q con cambios pide segunda pulsación
printf 'AB\n' > ed4.txt
pty_run "edit ed4.txt" 'X\x11\x11'
chk "primer Ctrl+Q no sale (confirmación)" "AB" "$(cat ed4.txt)"

echo
echo ">>> $PASS pasan, $FAILS fallan"
exit $([ $FAILS -eq 0 ] && echo 0 || echo 1)
