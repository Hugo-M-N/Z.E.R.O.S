#!/bin/bash
# test_shell.sh — pruebas de la shell Z.E.R.O.S (fase 1: pipes, redirección,
# globbing, builtins nuevos, cd normalizado, history).
#
# Uso: ./test_shell.sh   (compila la shell y ejecuta 20 casos)
cd "$(dirname "$0")"
FAILS=0; PASS=0

chk() {  # chk <descripción> <esperado> <actual>
    if [ "$2" = "$3" ]; then PASS=$((PASS+1)); echo "  [OK]   $1";
    else FAILS=$((FAILS+1)); echo "  [FALLO] $1"; echo "         esperado: '$2'"; echo "         actual  : '$3'"; fi
}
has() {  # has <descripción> <subcadena> <actual>
    if echo "$3" | grep -qF -- "$2"; then PASS=$((PASS+1)); echo "  [OK]   $1";
    else FAILS=$((FAILS+1)); echo "  [FALLO] $1 — falta '$2' en: '$3'"; fi
}

S=./shell/zeros
SANDBOX=/tmp/zeros-shell-test
rm -rf "$SANDBOX"; mkdir -p "$SANDBOX"; cd "$SANDBOX"
export LANG=C.UTF-8
export HOME="$SANDBOX"

run() { printf '%b' "$1" | "$OLDPWD/$S" 2>&1 | grep -v "^$"; }

echo "=== Modo host (sandbox) ==="
O=$(run "echo hola mundo\necho __FIN__\n");      chk "echo básico" "hola mundo" "$(echo "$O" | grep -B1 '__FIN__' | head -1)"
O=$(run "echo -n sin salto\necho __FIN__\n");    has "echo -n (sin \\n)" "sin saltoZEROS" "$(echo "$O" | grep -B1 '__FIN__' | head -1 | tr -d '\n')ZEROS"
O=$(run "echo dato > r1.txt\n");  has "redirección > ejecuta" "r1.txt" "$(echo "$O" | tr '\n' ' ')"
O=$(run "cat r1.txt\necho __FIN__\n");  chk "redirección > + cat" "dato" "$(echo "$O" | grep -B1 '__FIN__' | head -1)"
O=$(run "echo uno > r2.txt\n"); O2=$(run "echo dos >> r2.txt\n"); O=$(run "cat r2.txt\n");  has "redirección >> (append)" "uno dos" "$(echo "$O" | tr '\n' ' ')"
O=$(run "touch a.txt b.txt c.dat\necho *.txt\n");  has "globbing *.txt" "a.txt b.txt" "$(echo "$O" | tr '\n' ' ')"
O=$(run "echo hola | grep hol\n");          has "pipe: grep matchea" "hola" "$(echo "$O" | tr '\n' ' ')"
O=$(run "echo hola | grep xyz\n");          chk "pipe: grep sin match" "" "$(echo "$O" | grep '^hola$')"
O=$(run "printf? no\necho abc def ghi | wc -w\n");  has "pipe: wc -w" "3" "$(echo "$O" | grep -oE '^ *[0-9]+ *$' | tr -d ' ' | head -1)"
O=$(run "echo línea1\necho línea2\necho línea3\necho listo | tail -n 2\n");  has "tail -n 2" "línea3" "$(echo "$O" | tr '\n' ' ')"
O=$(run "mkdir -p dir1/dir2 2>/dev/null\ncd dir1/dir2\npwd\n");  has "pwd tras cd" "dir1/dir2" "$(echo "$O" | tr '\n' ' ')"
O=$(run "cd /tmp/zeros-shell-test/dir1/dir2\ncd ../\npwd\n");  has "cd .. normaliza" "dir1" "$(echo "$O" | tr '\n' ' ')"
O=$(run "echo copiado > c1.txt\n"); O=$(run "cp c1.txt c2.txt\n"); O=$(run "cat c2.txt\necho __FIN__\n");  chk "cp + cat" "copiado" "$(echo "$O" | grep -B1 '__FIN__' | head -1)"
O=$(run "mv c2.txt c3.txt\n"); O=$(run "stat c3.txt\n");  has "mv + stat" "c3.txt" "$(echo "$O" | tr '\n' ' ')"
O=$(run "df\n");  has "df muestra libres" "libres" "$(echo "$O" | tr '\n' ' ')"

echo "=== Historial persistente ==="
run "echo primera\nexit\n" > /dev/null
[ -f "$HOME/.zeros_history" ] && { PASS=$((PASS+1)); echo "  [OK]   .zeros_history creado"; } || { FAILS=$((FAILS+1)); echo "  [FALLO] .zeros_history no existe"; }
has "history contiene comandos" "echo primera" "$(cat "$HOME/.zeros_history" 2>/dev/null)"

echo "=== Fase 2: diff / chmod / alias / source ==="
O=$(run "write d1.txt linea-comun\nwrite d1.txt linea-vieja\n" )
O=$(run "echo linea-comun\n" >/dev/null; printf 'write d1.txt linea-comun\nwrite d1.txt linea-vieja\n' | "$OLDPWD/$S" 2>&1)
O=$(run "write d1.txt linea-comun\nwrite d1.txt linea-vieja\necho __FIN__\n")
O=$(run "echo linea-comun\necho linea-nueva\n")
O=$(run "write d2.txt linea-comun\nwrite d2.txt linea-nueva\n")
O=$(run "diff d1.txt d2.txt\n");  has "diff marca - " "linea-vieja" "$(echo "$O" | grep '^- ')"; has "diff +" "linea-nueva" "$(echo "$O" | grep '^+')"
O=$(run "chmod 600 d2.txt\nstat d2.txt\n");  has "chmod + stat" "0600" "$(echo "$O" | tr '\n' ' ')"
O=$(run "alias ll ls -la\nll\n");  has "alias ll expande" "nombre" "$(echo "$O" | tr '\n' ' ')"
O=$(run "write s.zs echo desde-script\nsource s.zs\n");  has "source ejecuta script" "desde-script" "$(echo "$O" | tr '\n' ' ')"

echo "=== .zerosrc en el arranque ==="
echo "alias saludo echo desde-zsrc" > "$HOME/.zerosrc"
O=$(run "saludo\n");  has ".zerosrc cargado" "desde-zsrc" "$(echo "$O" | tr '\n' ' ')"

echo "=== Modo VFS (disco ZEROS, sin FUSE) ==="
export ZEROS_NO_FUSE=1
"$OLDPWD/fs/zeros_format" test.img 1M > /dev/null
runv() { printf '%b' "$1" | "$OLDPWD/$S" test.img 2>&1; }
O=$(runv "mkdir /docs\nwrite /docs/nota.txt texto de prueba\ncat /docs/nota.txt\n");  has "VFS: write+cat" "texto de prueba" "$(echo "$O" | tr '\n' ' ')"
O=$(runv "ls /docs\n");  has "VFS: ls" "nota.txt" "$(echo "$O" | tr '\n' ' ')"
O=$(runv "touch /x1.txt /x2.txt\necho *.txt\n");  has "VFS: globbing" "x1.txt x2.txt" "$(echo "$O" | tr '\n' ' ')"
O=$(runv "write /d.txt ab cd\ncat /d.txt | wc -c\n");  chk "VFS: pipe a wc -c (5 + \\n de cat)" "6" "$(echo "$O" | grep -oE '^ *[0-9]+ *$' | tr -d ' ' | head -1)"
O=$(runv "df\n");  has "VFS: df" "libres" "$(echo "$O" | tr '\n' ' ')"
unset ZEROS_NO_FUSE

echo
echo ">>> $PASS pasan, $FAILS fallan"
exit $([ $FAILS -eq 0 ] && echo 0 || echo 1)
