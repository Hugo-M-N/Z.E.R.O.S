# Makefile — Z.E.R.O.S Shell v0.5
#
# Estructura modular:
#   shell_core.c      — REPL genérico, parser, dispatch
#   shell_readline.c  — Adaptador readline (autocompletado, historial)
#   shell_builtins.c  — Comandos internos
#   shell_fuse.c      — Montaje/desmontaje FUSE
#   shell_tui.c       — TUI mode (ncurses, paneles, status bar)
#   shell.c           — main()
#   editor.c          — Editor de texto integrado
#
# Flags de compilación:
#   -Wall -Wextra  : activa todos los warnings útiles
#   -g             : incluye símbolos de debug para gdb/valgrind
#   -std=c11       : estándar C moderno
#   -I../fs        : para encontrar zeros_mount.h y zeros_fs.h

CC      = gcc
CFLAGS  = -Wall -Wextra -g -std=c11 -I../fs
LIBS    = -lreadline -lncursesw
TARGET  = zeros

# Shell sources (modulares)
SHELL_SRC = shell.c shell_core.c shell_builtins.c shell_fuse.c shell_readline.c

# TUI
TUI_SRC = shell_tui.c shell_tui_status.c shell_tui_panels.c shell_tui_config.c

# Editor
EDIT_SRC = editor.c

# Filesystem
FS_SRC   = ../fs/vfs.c ../fs/vfs_zeros.c ../fs/vfs_host.c ../fs/zeros_mount.c

SRC = $(SHELL_SRC) $(TUI_SRC) $(EDIT_SRC) $(FS_SRC)

# Headers que causan recompilación completa si cambian
DEPS = shell.h shell_tui.h editor.h ../fs/vfs.h ../fs/zeros_mount.h ../fs/zeros_fs.h

all: $(TARGET)

$(TARGET): $(SRC) $(DEPS)
	$(CC) $(CFLAGS) -o $(TARGET) $(SRC) $(LIBS)

clean:
	rm -f $(TARGET)

.PHONY: all clean
