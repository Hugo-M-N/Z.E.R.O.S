#!/usr/bin/env python3
"""Barrido EN: editor.c, shell_core.c, shell.c, shell_fuse.c, shell_tui*.c"""
import sys

files = {
 'shell/editor.c': [
  (r'" %s%s — %d líneas  %d:%d"', r'" %s%s - %d lines  %d:%d"'),
  (r'"  Sin nombre de archivo — no se puede guardar"', r'"  Unnamed file - cannot save"'),
  (r'"  Deshacer — %d nivel%s restante%s"', r'"  Undo - %d level(s) left"'),
  (r'"  Buscar: %s  [↓ siguiente  ↑ anterior  ESC cancelar]"', r'"  Find: %s  [Down next  Up prev  ESC cancel]"'),
  (r'"  \'%s\' no encontrado"', r'"  \'%s\' not found"'),
  (r'"  Nada que deshacer"', r'"  Nothing to undo"'),
  (r'"  Hay cambios sin guardar. Ctrl+Q otra vez para salir sin guardar."', r'"  Unsaved changes. Ctrl+Q again to quit without saving."'),
  (r'"  Guardado: %d bytes"', r'"  Saved: %d bytes"'),
  (r'"  Error al guardar"', r'"  Save error"'),
  (r'"  Error: sin memoria"', r'"  Error: out of memory"'),
  (r'"  Sin nombre de archivo"', r'"  Unnamed file"'),
  (r'"editor: no se puede crear \'%s\'\\n"', r'"editor: cannot create \'%s\'\\n"'),
  (r'"editor: no se pudo activar modo raw\\n"', r'"editor: cannot enable raw mode\\n"'),
  (r'"  Ctrl+S guardar  Ctrl+Q salir  Ctrl+F buscar  Ctrl+Z deshacer"', r'"  Ctrl+S save  Ctrl+Q quit  Ctrl+F find  Ctrl+Z undo"'),
 ],
 'shell/shell_core.c': [
  (r'"alias: tabla llena o nombre inválido\\n"', r'"alias: table full or invalid name\\n"'),
  (r'"alias: %s → %s\\n"', r'"alias: %s -> %s\\n"'),
  (r'"\\033[7m  Más (Enter continúa, q sale) \\033[m"', r'"\\033[7m  More (Enter continues, q quits) \\033[m"'),
 ],
 'shell/shell.c': [
  (r'"Z.E.R.O.S Shell v0.5 — disco \'%s\' (VFS directo)\\n"', r'"Z.E.R.O.S Shell v0.5 - disk \'%s\' (direct VFS)\\n"'),
  (r'"Z.E.R.O.S Shell v0.5 — modo host\\n"', r'"Z.E.R.O.S Shell v0.5 - host mode\\n"'),
 ],
 'shell/shell_fuse.c': [
  (r'"zeros: zeros_fuse encontrado pero no montó\\n"', r'"zeros: zeros_fuse found but did not mount\\n"'),
 ],
 'shell/shell_tui.c': [
  (r'"Ctrl+C — línea limpia"', r'"Ctrl+C - line cleared"'),
  (r'"edit: uso: edit <fichero>"', r'"edit: usage: edit <file>"'),
  (r'"Apagando el sistema..."', r'"Shutting down..."'),
  (r'"Modo: %s"', r'"Mode: %s"'),
  (r'"F1=Ayuda, F2=Panel, F3=Modo, F4=Config"', r'"F1=Help, F2=Panel, F3=Mode, F4=Config"'),
  (r'"Archivos"', r'"Files"'),
 ],
}

cnt = 0
for f, D in files.items():
    s = open(f).read()
    for old, new in D:
        if old in s:
            s = s.replace(old, new)
            cnt += 1
    open(f, 'w').write(s)
print(f"aplicados: {cnt}")
