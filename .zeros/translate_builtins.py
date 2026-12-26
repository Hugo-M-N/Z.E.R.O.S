#!/usr/bin/env python3
"""Barrido EN: shell_builtins.c — traducción de strings de UI."""
import sys

p = 'shell/shell_builtins.c'
s = open(p).read()

D = [
 (r'¿Actualizar modelo antes de apagar? [s/N]: ', r'Update AI model before shutdown? [y/N]: '),
 (r'(TODO: guardado de modelo no implementado aún)', r'(TODO: model saving not implemented yet)'),
 (r'Apagando el sistema...', r'Shutting down...'),
 (r'  ─────────────────────────────────────────', r'  -----------------------------------------'),
 (r'  cd [dir]              Cambia de directorio', r'  cd [dir]              Change directory'),
 (r'  exit                  Sale de la shell', r'  exit                  Leave the shell'),
 (r'  shutdown              Apaga el sistema', r'  shutdown              Power off the system'),
 (r'  clear                 Limpia la pantalla', r'  clear                 Clear the screen'),
 (r'  help                  Muestra esta ayuda', r'  help                  Show this help'),
 (r'  Tab                   Autocompleta', r'  Tab                   Autocomplete'),
 (r'  Flechas               Historial (persistente)', r'  Arrows                History (persistent)'),
 (r'  ls   [path]           Lista directorio', r'  ls   [path]           List directory'),
 (r'  pwd                   Ruta actual', r'  pwd                   Current path'),
 (r'  mkdir <path>          Crea directorio', r'  mkdir <path>          Create directory'),
 (r'  touch <path> [p2...]  Crea archivos vacíos', r'  touch <path> [p2...]  Create empty files'),
 (r'  cp    <o> <d>         Copia archivo', r'  cp    <o> <d>         Copy file'),
 (r'  mv    <o> <d>         Mueve archivo', r'  mv    <o> <d>         Move file'),
 (r'  cat   <path>          Lee archivo', r'  cat   <path>          Read file'),
 (r'  write <path> <texto>  Escribe en archivo', r'  write <path> <text>   Write to file'),
 (r'  rm    <path>          Elimina archivo o dir vacío', r'  rm    <path>          Remove file or empty dir'),
 (r'  stat  <path>          Info del archivo', r'  stat  <path>          File info'),
 (r'  df                    Estado del disco', r'  df                    Disk status'),
 (r'  grep  [-i] [-n] pat [f...]  Busca en ficheros o stdin', r'  grep  [-i] [-n] pat [f...]  Search files or stdin'),
 (r'  wc    [-l|-w|-c] [f...]     Cuenta líneas/palabras/caracteres', r'  wc    [-l|-w|-c] [f...]     Count lines/words/chars'),
 (r'  head/tail [-n N] [f]  Primeras/últimas N líneas', r'  head/tail [-n N] [f]  First/last N lines'),
 (r'  diff  <f1> <f2>       Diferencias línea a línea', r'  diff  <f1> <f2>       Line-by-line differences'),
 (r'  chmod <octal> <path>  Cambia permisos', r'  chmod <octal> <path>  Change permissions'),
 (r'  source <script>       Ejecuta un script línea a línea', r'  source <script>       Run a script line by line'),
 (r'  alias [n cmd]         Define/lista atajos', r'  alias [n cmd]         Define/list shortcuts'),
 (r'  more                  Pagina la entrada (q sale)', r'  more                  Paginate input (q quits)'),
 (r'  edit  <path>          Abre el editor de texto', r'  edit  <path>          Open the text editor'),
 (r'  echo  [-n] texto      Escribe por stdout', r'  echo  [-n] text       Write to stdout'),
 (r'  cc    <path.c> [-o s] Compila un archivo C con TCC', r'  cc    <path.c> [-o s] Compile a C file with TCC'),
 (r'  Pipeline: cmd1 | cmd2     Redirección: > >> <', r'  Pipeline: cmd1 | cmd2     Redirection: > >> <'),
 (r'  Comodines: * ?            Historial persistente en ~/.zeros_history', r'  Wildcards: * ?            Persistent history in ~/.zeros_history'),
 (r'zeros: cd: HOME no definido', r'zeros: cd: HOME not set'),
 (r'uso: mkdir <path>', r'usage: mkdir <path>'),
 (r'uso: touch <path> [path2...]', r'usage: touch <path> [path2...]'),
 (r'uso: cp <origen> <destino>', r'usage: cp <source> <dest>'),
 (r'uso: mv <origen> <destino>', r'usage: mv <source> <dest>'),
 (r'uso: cat <path>', r'usage: cat <path>'),
 (r'uso: write <path> <texto>', r'usage: write <path> <text>'),
 (r'uso: rm <path>', r'usage: rm <path>'),
 (r'uso: stat <path>', r'usage: stat <path>'),
 (r'uso: edit <path>', r'usage: edit <path>'),
 (r"cp: no se puede leer '%s' (¿existe? ¿es un directorio?)", r"cp: cannot read '%s' (missing, or is a directory?)"),
 (r"cp: no se puede escribir '%s'", r"cp: cannot write '%s'"),
 (r"mv: no se puede leer '%s' (¿existe? ¿es un directorio?)", r"mv: cannot read '%s' (missing, or is a directory?)"),
 (r"mv: no se puede escribir '%s'", r"mv: cannot write '%s'"),
 (r'uso: grep [-i] [-n] patrón [fichero...]', r'usage: grep [-i] [-n] pattern [file...]'),
 (r'grep: opción -%c desconocida', r'grep: unknown option -%c'),
 (r"grep: no se puede leer '%s'", r"grep: cannot read '%s'"),
 (r"head: opción '%s' desconocida", r"head: unknown option '%s'"),
 (r'head: no se puede leer la fuente', r'head: cannot read source'),
 (r"tail: opción '%s' desconocida", r"tail: unknown option '%s'"),
 (r'tail: no se puede leer la fuente', r'tail: cannot read source'),
 (r'  (idénticos)', r'  (identical)'),
 (r'chmod: %s → %s', r'chmod: %s -> %s'),
 (r'  Más (Enter continúa, q sale) ', r'  More (Enter continues, q quits) '),
 (r"cc: no se puede leer '%s'", r"cc: cannot read '%s'"),
 (r'cc: no se puede crear temporal en /tmp', r'cc: cannot create temp file in /tmp'),
 (r'cc: tcc no encontrado', r'cc: tcc not found'),
 (r'cc: no se puede leer el binario temporal', r'cc: cannot read the temp binary'),
 (r"cc: no se puede escribir en '%s'", r"cc: cannot write to '%s'"),
 (r'cc: compilado → %s', r'cc: built -> %s'),
 (r'  tamaño      : %llu MiB (%llu bloques de %llu B)', r'  size        : %llu MiB (%llu blocks of %llu B)'),
 (r'  libres      : %llu MiB (%.1f%%)', r'  free        : %llu MiB (%.1f%%)'),
 (r'  inodos libres: %llu', r'  free inodes : %llu'),
]

cnt = 0
missing = []
for old, new in D:
    if old in s:
        s = s.replace(old, new)
        cnt += 1
    else:
        missing.append(old[:50])

open(p, 'w').write(s)
print(f"aplicados: {cnt}/{len(D)}")
if missing:
    print("NO ENCONTRADOS:")
    for m in missing:
        print("  -", m)
