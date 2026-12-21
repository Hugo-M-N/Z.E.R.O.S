# Makefile raíz — Z.E.R.O.S
#
# Compila todos los componentes del sistema.
# Uso:
#   make          — compila todo
#   make fs       — solo filesystem tools
#   make shell    — solo shell
#   make ai       — solo módulos de IA (IPC)
#   make clean    — limpia todo
#   make cleanall — limpia todo incluyendo imágenes de disco
#
# Nota: la shell depende de readline (solo Linux).
# Los módulos de IA (ipc.c) compilan sin dependencias externas.

.PHONY: all fs shell ai clean cleanall

all: fs shell ai

# ── Filesystem tools ──────────────────────────────────────

fs:
	$(MAKE) -C fs

# ── Shell (Linux mode) ───────────────────────────────────

shell:
	$(MAKE) -C shell

# ── Módulos de IA ─────────────────────────────────────────

ai/ipc.o: ai/ipc.c ai/ipc.h
	gcc -Wall -Wextra -g -std=c11 -c ai/ipc.c -o ai/ipc.o

ai: ai/ipc.o

# ── Limpieza ──────────────────────────────────────────────

clean:
	$(MAKE) -C fs clean
	$(MAKE) -C shell clean
	rm -f ai/*.o

cleanall: clean
	rm -f vm/*.iso vm/*.img vm/kernel.img vm/initramfs.img
