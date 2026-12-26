#!/bin/bash
# run.sh — Lanza Z.E.R.O.S en QEMU (Arch Linux)
#
# Uso:
#   ./run.sh              — arranca con KVM (rápido)
#   ./run.sh --no-kvm     — arranca sin KVM (lento, para depurar)
#   ./run.sh --gui        — arranca con ventana gráfica (default)
#   ./run.sh --nographic  — arranca sin GUI (solo terminal)

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

KERNEL="$SCRIPT_DIR/kernel.img"
INITRAMFS="$SCRIPT_DIR/initramfs.img"
DISK="$SCRIPT_DIR/disk.img"

# Verificar archivos
for f in "$KERNEL" "$INITRAMFS"; do
    if [ ! -f "$f" ]; then
        echo "ERROR: $f no existe. Ejecuta ./build_arch.sh primero."
        exit 1
    fi
done

# Opciones
KVM="-enable-kvm"
GUI="-display gtk"
SERIAL=""
# fbcon a 1024x768 (128 columnas x 48 filas): la sidebar es práctica,
# el help casi cabe entero y hay espacio para diff/editor compartidos.
CONSOLE="console=tty0 vga=0x317 quiet"

for arg in "$@"; do
    case "$arg" in
        --no-kvm)     KVM="" ;;
        --gui)        GUI="-display gtk" ;;
        --nographic)  GUI="-display none"; SERIAL="-serial mon:stdio"; CONSOLE="console=ttyS0 quiet" ;;
        --help|-h)
            echo "Uso: $0 [--no-kvm] [--gui] [--nographic]"
            echo ""
            echo "Opciones:"
            echo "  --no-kvm      Sin aceleración KVM (lento)"
            echo "  --gui         Con ventana gráfica (default)"
            echo "  --nographic   Sin GUI, solo terminal"
            exit 0
            ;;
    esac
done

QEMU_ARGS=()
QEMU_ARGS+=(-kernel "$KERNEL")
QEMU_ARGS+=(-initrd "$INITRAMFS")
# VESA 1024x768 desde el arranque: simpledrm + fbcon activos desde el
# primer segundo (el virtio-gpu dejaba segundos de "Display not active";
# sus módulos siguen en el initramfs para el futuro).
QEMU_ARGS+=(-append "$CONSOLE vga=0x317")
QEMU_ARGS+=(-m 256M)
QEMU_ARGS+=(-k es)

if [ -f "$DISK" ]; then
    QEMU_ARGS+=(-drive "file=$DISK,format=raw,if=virtio")
fi

[ -n "$KVM" ] && QEMU_ARGS+=($KVM)
[ -n "$GUI" ] && QEMU_ARGS+=($GUI)
[ -n "$SERIAL" ] && QEMU_ARGS+=($SERIAL)

if [ -n "$SERIAL" ]; then
    echo "    (consola serie interactiva: para salir de QEMU pulsa Ctrl+A y luego x)"
fi

echo "==> Z.E.R.O.S — arrancando en QEMU..."
echo "    kernel:    $KERNEL"
echo "    initramfs: $INITRAMFS"
[ -f "$DISK" ] && echo "    disco:     $DISK"
echo "    KVM:       ${KVM:-deshabilitado}"
echo ""

exec qemu-system-x86_64 "${QEMU_ARGS[@]}"
