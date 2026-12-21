#!/bin/bash
# build_arch.sh — Construye el initramfs de Z.E.R.O.S (Arch Linux)
#
# Equivalente a build.sh pero adaptado para Arch Linux.
# El build.sh original está pensado para Ubuntu/WSL.
#
# Salida:
#   vm/kernel.img      — kernel de Linux
#   vm/initramfs.img   — sistema base en RAM
#   vm/disk.img        — disco ZEROS persistente (solo se crea la primera vez)
#   vm/zeros.iso       — ISO arrancable (opcional)

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT="$SCRIPT_DIR/.."

BUILD_DIR="/tmp/zeros_vm_build"
INITRAMFS="$BUILD_DIR/initramfs"

mkdir -p "$BUILD_DIR"
rm -f "$BUILD_DIR"/k_*.o "$BUILD_DIR"/zkernel.elf \
      "$BUILD_DIR/zeros_format" "$BUILD_DIR/zeros_populate" \
      "$BUILD_DIR/update" "$BUILD_DIR/upgrade" \
      "$BUILD_DIR/zeros_shell_update" "$BUILD_DIR/zeros_fuse" \
      "$BUILD_DIR/zeros" "$BUILD_DIR/init"

OUT_INITRAMFS="$SCRIPT_DIR/initramfs.img"
OUT_KERNEL="$SCRIPT_DIR/kernel.img"
OUT_ISO="$SCRIPT_DIR/zeros.iso"

# ── 1. Dependencias ───────────────────────────────────────

echo "==> Comprobando dependencias..."

check_pkg() {
    if ! command -v "$1" >/dev/null 2>&1; then
        echo "  ERROR: $1 no encontrado. Instala con: sudo pacman -S $2"
        exit 1
    fi
}

check_pkg nasm nasm
check_pkg curl curl
check_pkg xorriso libisoburn

# gcc -m32 necesita lib32-gcc-libs y lib32-glibc
if ! echo 'int main(){return 0;}' | gcc -m32 -x c - -o /tmp/test32 2>/dev/null; then
    echo "  ERROR: gcc -m32 no funciona. Instala con:"
    echo "    sudo pacman -S lib32-gcc-libs lib32-glibc"
    exit 1
fi

# fuse3
if ! pkg-config fuse3 --exists 2>/dev/null; then
    echo "  ERROR: fuse3 no encontrado. Instala con: sudo pacman -S fuse3"
    exit 1
fi

# tcc
if ! command -v tcc >/dev/null 2>&1; then
    echo "  ERROR: tcc no encontrado. Instala con: sudo pacman -S tcc"
    exit 1
fi

# musl — Arch lo instala en /usr/lib/musl/include/ y /usr/lib/musl/lib/
if [ ! -d /usr/lib/musl/include ] || [ ! -d /usr/lib/musl/lib ]; then
    echo "  ERROR: musl no encontrado. Instala con: sudo pacman -S musl"
    exit 1
fi

echo "    Todas las dependencias OK."

# ── 2. BusyBox estático ───────────────────────────────────
# Arch no tiene busybox-static. Descargamos uno pre-compilado.

echo "==> Buscando BusyBox estático..."
BUSYBOX_BIN=""
for candidate in /usr/bin/busybox /usr/sbin/busybox; do
    if [ -f "$candidate" ] && file "$candidate" | grep -q "statically linked"; then
        BUSYBOX_BIN="$candidate"
        break
    fi
done

if [ -z "$BUSYBOX_BIN" ]; then
    echo "    BusyBox estático no encontrado — descargando de busybox.net..."
    BUSYBOX_URL="https://busybox.net/downloads/binaries/1.35.0-x86_64-linux-musl/busybox"
    BUSYBOX_BIN="$BUILD_DIR/busybox"
    curl -sL -o "$BUSYBOX_BIN" "$BUSYBOX_URL"
    chmod +x "$BUSYBOX_BIN"
    if ! file "$BUSYBOX_BIN" | grep -q "statically linked"; then
        echo "  ERROR: no se pudo obtener BusyBox estático."
        echo "  Opciones manuales:"
        echo "    1. Compilar desde source: https://busybox.net"
        echo "    2. Copiar un busybox-static desde otro sistema"
        exit 1
    fi
    echo "    BusyBox descargado: $(du -sh "$BUSYBOX_BIN" | cut -f1)"
else
    echo "    Usando: $BUSYBOX_BIN"
fi

# ── 3. Kernel bare metal (opcional — requiere nasm) ──────

echo "==> Compilando kernel bare metal (i386, arch/x86)..."
KARCH="$PROJECT/kernel/arch/x86"
KROOT="$PROJECT/kernel"
KCFLAGS="-m32 -ffreestanding -nostdlib -fno-stack-protector -Wall -Wextra"

nasm -f elf32 "$KARCH/boot.s"      -o "$BUILD_DIR/k_boot.o"
nasm -f elf32 "$KARCH/gdt_flush.s" -o "$BUILD_DIR/k_gdt_flush.o"
nasm -f elf32 "$KARCH/isr.s"       -o "$BUILD_DIR/k_isr.o"

for src in "$KARCH/console.c" "$KARCH/gdt.c" "$KARCH/idt.c" \
           "$KARCH/pic.c"     "$KARCH/paging.c" "$KARCH/timer.c" \
           "$KARCH/pci.c"     "$KARCH/ahci.c" "$KARCH/disk.c" \
           "$KARCH/keyboard.c" "$KARCH/input.c" "$KARCH/arch.c" \
           "$KROOT/pmm.c"     "$KROOT/heap.c" "$KROOT/scheduler.c" \
           "$KROOT/kstring.c" "$KROOT/kzeros.c" "$KROOT/keditor.c" "$KROOT/kshell.c" "$KROOT/kernel.c"; do
    base=$(basename "$src" .c)
    gcc $KCFLAGS -I"$KROOT" -I"$KARCH" -I"$PROJECT/fs" -c "$src" -o "$BUILD_DIR/k_${base}.o"
done

ld -m elf_i386 -T "$KARCH/kernel.ld" \
    -o "$BUILD_DIR/zkernel.elf" \
    "$BUILD_DIR/k_boot.o" \
    "$BUILD_DIR/k_gdt_flush.o" \
    "$BUILD_DIR/k_isr.o" \
    "$BUILD_DIR/k_console.o" \
    "$BUILD_DIR/k_gdt.o" \
    "$BUILD_DIR/k_idt.o" \
    "$BUILD_DIR/k_pic.o" \
    "$BUILD_DIR/k_paging.o" \
    "$BUILD_DIR/k_timer.o" \
    "$BUILD_DIR/k_pci.o" \
    "$BUILD_DIR/k_ahci.o" \
    "$BUILD_DIR/k_disk.o" \
    "$BUILD_DIR/k_keyboard.o" \
    "$BUILD_DIR/k_input.o" \
    "$BUILD_DIR/k_arch.o" \
    "$BUILD_DIR/k_pmm.o" \
    "$BUILD_DIR/k_heap.o" \
    "$BUILD_DIR/k_scheduler.o" \
    "$BUILD_DIR/k_kstring.o" \
    "$BUILD_DIR/k_kzeros.o" \
    "$BUILD_DIR/k_keditor.o" \
    "$BUILD_DIR/k_kshell.o" \
    "$BUILD_DIR/k_kernel.o"
echo "    kernel: $(du -sh "$BUILD_DIR/zkernel.elf" | cut -f1)"

# ── 4. Compilar init ─────────────────────────────────────

echo "==> Compilando init..."
gcc -Wall -Wextra -std=c11 -static \
    -o "$BUILD_DIR/init" \
    "$SCRIPT_DIR/init.c"

# ── 5. Compilar shell (dinámico — Arch no tiene libs estáticas de readline) ─

echo "==> Compilando shell (dinámica)..."
cd "$PROJECT/shell"
gcc -Wall -Wextra -std=c11 -I../fs \
    -o "$BUILD_DIR/zeros" \
    shell.c shell_core.c shell_builtins.c shell_fuse.c shell_readline.c \
    shell_tui.c shell_tui_status.c shell_tui_panels.c shell_tui_config.c \
    editor.c \
    ../fs/vfs.c ../fs/vfs_zeros.c ../fs/vfs_host.c \
    ../fs/zeros_mount.c \
    -lreadline -lncurses -ltinfo

# ── 6. Compilar filesystem tools ─────────────────────────

echo "==> Compilando zeros_format..."
cd "$PROJECT/fs"
gcc -Wall -Wextra -std=c11 -static \
    -o "$BUILD_DIR/zeros_format" \
    zeros_format.c

echo "==> Compilando zeros_populate..."
gcc -Wall -Wextra -std=c11 -static \
    -o "$BUILD_DIR/zeros_populate" \
    zeros_populate.c zeros_mount.c

echo "==> Compilando update..."
gcc -Wall -Wextra -std=c11 -static \
    -o "$BUILD_DIR/update" \
    zeros_update.c zeros_mount.c

echo "==> Compilando upgrade..."
gcc -Wall -Wextra -std=c11 -static \
    -o "$BUILD_DIR/upgrade" \
    zeros_upgrade.c zeros_mount.c

echo "==> Compilando zeros_shell_update..."
gcc -Wall -Wextra -std=c11 -static \
    -o "$BUILD_DIR/zeros_shell_update" \
    zeros_shell_update.c

echo "==> Compilando zeros_fuse (dinámico)..."
FUSE_CFLAGS=$(pkg-config fuse3 --cflags)
FUSE_LIBS=$(pkg-config fuse3 --libs)
gcc -Wall -Wextra -std=c11 -I. $FUSE_CFLAGS \
    -o "$BUILD_DIR/zeros_fuse" \
    zeros_fuse.c zeros_mount.c \
    $FUSE_LIBS
echo "    zeros_fuse compilado."

# ── 7. Copiar binario de la shell al repo ─────────────────

echo "==> Copiando binario de la shell al repo..."
mkdir -p "$PROJECT/bin"
cp "$BUILD_DIR/zeros" "$PROJECT/bin/zeros"

# ── 8. Preparar disco ZEROS ──────────────────────────────

echo "==> Preparando disco ZEROS..."
cd "$PROJECT/fs"
if [ ! -f "$SCRIPT_DIR/disk.img" ]; then
    echo "    Primera vez — formateando disco nuevo (8 MB)..."
    "$BUILD_DIR/zeros_format" "$SCRIPT_DIR/disk.img" 8M
else
    echo "    Disco existente conservado."
fi

# ── 9. Construir initramfs ───────────────────────────────

echo "==> Construyendo initramfs en $INITRAMFS..."
rm -rf "$INITRAMFS"
mkdir -p "$INITRAMFS"/{bin,dev,proc,sys,tmp,disk,usr/include,usr/lib,lib/modules}

# Copiar binarios
cp "$BUILD_DIR/init"            "$INITRAMFS/init"
cp "$BUILD_DIR/zeros"           "$INITRAMFS/bin/zeros"
cp "$BUILD_DIR/zeros_format"    "$INITRAMFS/bin/zeros_format"
cp "$BUILD_DIR/zeros_populate"  "$INITRAMFS/bin/zeros_populate"
cp "$BUILD_DIR/update"          "$INITRAMFS/bin/update"
cp "$BUILD_DIR/upgrade"         "$INITRAMFS/bin/upgrade"
cp "$BUILD_DIR/zeros_shell_update" "$INITRAMFS/bin/zeros_shell_update"
cp "$BUILD_DIR/zeros_fuse"      "$INITRAMFS/bin/zeros_fuse"
cp "$BUSYBOX_BIN"               "$INITRAMFS/bin/busybox"

chmod +x "$INITRAMFS/init"
chmod +x "$INITRAMFS/bin/zeros"
chmod +x "$INITRAMFS/bin/zeros_format"
chmod +x "$INITRAMFS/bin/zeros_populate"
chmod +x "$INITRAMFS/bin/update"
chmod +x "$INITRAMFS/bin/upgrade"
chmod +x "$INITRAMFS/bin/zeros_shell_update"
chmod +x "$INITRAMFS/bin/zeros_fuse"
chmod +x "$INITRAMFS/bin/busybox"

# ── 10. Symlinks de BusyBox ──────────────────────────────

echo "==> Creando symlinks de BusyBox..."
for tool in sh ash make find grep sed awk cut sort uniq \
            head tail wc diff cp mv ln chmod echo printf \
            sleep true false test uname dmesg loadkmap \
            ifconfig route ping wget; do
    if "$BUSYBOX_BIN" --list 2>/dev/null | grep -qx "$tool"; then
        ln -sf /bin/busybox "$INITRAMFS/bin/$tool"
    fi
done

# ── 11. Módulos del kernel ───────────────────────────────

echo "==> Copiando módulos de almacenamiento del kernel..."
KVER=$(ls /lib/modules/ | sort -V | tail -1)
KMOD="/lib/modules/$KVER"
mkdir -p "$INITRAMFS/lib/modules"

for name in scsi_mod libata libahci ahci ata_piix sd_mod virtio virtio_blk e1000 fuse; do
    found=$(find "$KMOD" \
        \( -name "${name}.ko" -o -name "${name}.ko.gz" -o -name "${name}.ko.zst" -o -name "${name}.ko.xz" \) \
        2>/dev/null | head -1)
    if [ -z "$found" ]; then
        echo "    (no encontrado: $name — puede estar compilado en el kernel)"
        continue
    fi
    case "$found" in
        *.ko.gz)  zcat "$found" > "$INITRAMFS/lib/modules/${name}.ko" ;;
        *.ko.zst) zstd -d -q "$found" -o "$INITRAMFS/lib/modules/${name}.ko" ;;
        *.ko.xz)  xz -d -k "$found" -c > "$INITRAMFS/lib/modules/${name}.ko" ;;
        *)        cp "$found" "$INITRAMFS/lib/modules/${name}.ko" ;;
    esac
    echo "    $name ($(du -sh "$INITRAMFS/lib/modules/${name}.ko" | cut -f1))"
done

# ── 12. Librerías dinámicas de la shell ──────────────────
# La shell se compila dinámico (readline/ncurses no están estáticos en Arch).
# Copiamos todas las .so necesarias al initramfs.

echo "==> Copiando librerías dinámicas de la shell..."
ldd "$BUILD_DIR/zeros" | grep -o '/[^ ]*' | while read -r lib; do
    [ -f "$lib" ] || continue
    dest_dir="$INITRAMFS$(dirname "$lib")"
    mkdir -p "$dest_dir"
    cp -n "$lib" "$dest_dir/"
done

# Also copy libgcc_s for 32-bit (init uses 32-bit compat?)
LIB64="$INITRAMFS/usr/lib"
mkdir -p "$LIB64"
for libname in libreadline libncurses libtinfo; do
    found=$(find /usr/lib -maxdepth 1 -name "${libname}.so*" 2>/dev/null | head -1)
    if [ -n "$found" ]; then
        cp -n "$found" "$LIB64/"
        # Copy symlinks too
        cp -Pn "$(readlink -f "$found")" "$LIB64/" 2>/dev/null || true
    fi
done
echo "    Librerías de la shell copiadas."

# ── 13. curl ─────────────────────────────────────────────

echo "==> Añadiendo curl (descargas HTTPS)..."
CURL_BIN=$(command -v curl)
cp "$CURL_BIN" "$INITRAMFS/bin/curl"
chmod +x "$INITRAMFS/bin/curl"
ldd "$CURL_BIN" | grep -o '/[^ ]*' | while read -r lib; do
    [ -f "$lib" ] || continue
    dest_dir="$INITRAMFS$(dirname "$lib")"
    mkdir -p "$dest_dir"
    cp -n "$lib" "$dest_dir/"
done
echo "    curl listo: $(du -sh "$INITRAMFS/bin/curl" | cut -f1)"

# ── 14. FUSE runtime ─────────────────────────────────────

echo "==> Añadiendo FUSE runtime..."
FUSERMOUNT=$(command -v fusermount3 2>/dev/null || command -v fusermount 2>/dev/null || true)
if [ -n "$FUSERMOUNT" ]; then
    cp "$FUSERMOUNT" "$INITRAMFS/bin/$(basename "$FUSERMOUNT")"
    chmod +x "$INITRAMFS/bin/$(basename "$FUSERMOUNT")"
    [ -u "$FUSERMOUNT" ] && chmod u+s "$INITRAMFS/bin/$(basename "$FUSERMOUNT")"
    echo "    $(basename "$FUSERMOUNT") copiado."
fi
echo "    Copiando librerías de zeros_fuse..."
ldd "$BUILD_DIR/zeros_fuse" | grep -o '/[^ ]*' | while read -r lib; do
    [ -f "$lib" ] || continue
    dest_dir="$INITRAMFS$(dirname "$lib")"
    mkdir -p "$dest_dir"
    cp -n "$lib" "$dest_dir/"
done
echo "    FUSE runtime listo."

# ── 15. readline y ncurses headers ───────────────────────

echo "==> Añadiendo readline y ncurses (para recompilar la shell con TCC)..."
[ -d /usr/include/readline ] && cp -r /usr/include/readline "$INITRAMFS/usr/include/"
for h in ncurses.h curses.h term.h termcap.h; do
    [ -f "/usr/include/$h" ] && cp "/usr/include/$h" "$INITRAMFS/usr/include/"
done
[ -d /usr/include/ncursesw ] && cp -r /usr/include/ncursesw "$INITRAMFS/usr/include/"

# Copiar .so de readline/ncurses para linking dinámico
SYSLIB="$INITRAMFS/usr/lib"
mkdir -p "$SYSLIB"
for libname in readline ncurses tinfo; do
    found=$(find /usr/lib -maxdepth 1 -name "lib${libname}.so*" 2>/dev/null | head -1)
    if [ -n "$found" ]; then
        cp -Pn "$found" "$SYSLIB/" 2>/dev/null || cp -n "$found" "$SYSLIB/"
        echo "    lib${libname}: $(basename "$found")"
    fi
done
echo "    readline y ncurses listos."

echo "==> Copiando base de datos terminfo..."
if [ -d /usr/share/terminfo ]; then
    mkdir -p "$INITRAMFS/usr/share/terminfo"
    cp -r /usr/share/terminfo/* "$INITRAMFS/usr/share/terminfo/"
    echo "    terminfo: $(du -sh "$INITRAMFS/usr/share/terminfo" | cut -f1)"
else
    echo "    Aviso: /usr/share/terminfo no encontrado"
fi

# ── 16. Certificados CA ──────────────────────────────────

echo "==> Copiando certificados CA (HTTPS)..."
mkdir -p "$INITRAMFS/etc/ssl/certs"
for ca in /etc/ssl/certs/ca-certificates.crt \
          /etc/pki/tls/certs/ca-bundle.crt; do
    if [ -f "$ca" ]; then
        cp "$ca" "$INITRAMFS/etc/ssl/certs/ca-certificates.crt"
        echo "    CA bundle: $(du -sh "$ca" | cut -f1)"
        break
    fi
done

# ── 17. Script DHCP ──────────────────────────────────────

echo "==> Creando script DHCP..."
mkdir -p "$INITRAMFS/usr/share/udhcpc"
cat > "$INITRAMFS/usr/share/udhcpc/default.script" << 'DHCPEOF'
#!/bin/sh
case "$1" in
    bound|renew)
        ifconfig $interface $ip netmask $subnet
        [ -n "$router" ] && route add default gw $router
        [ -n "$dns"    ] && echo "nameserver $dns" > /etc/resolv.conf
        ;;
    deconfig)
        ifconfig $interface 0.0.0.0
        ;;
esac
exit 0
DHCPEOF
chmod +x "$INITRAMFS/usr/share/udhcpc/default.script"
echo "    Script DHCP listo."

# ── 18. Mapa de teclado español ──────────────────────────

echo "==> Generando mapa de teclado español..."
mkdir -p "$INITRAMFS/etc"
ES_KMAP=$(find /usr/share/kbd/keymaps /usr/share/keymaps \
               -name "es.kmap.gz" -o -name "es.map.gz" 2>/dev/null | head -1)
if [ -n "$ES_KMAP" ]; then
    if command -v loadkeys >/dev/null 2>&1; then
        zcat "$ES_KMAP" | loadkeys --bkeymap > "$INITRAMFS/etc/es.bkmap" 2>/dev/null \
            && echo "    Keymap español generado." \
            || echo "    Aviso: no se pudo generar el keymap (cargado en arranque)."
    else
        cp "$ES_KMAP" "$INITRAMFS/etc/es.kmap.gz"
        echo "    Keymap copiado (loadkeys no disponible en build)."
    fi
else
    echo "    Aviso: keymap español no encontrado."
fi

# ── 19. TCC + musl libc ─────────────────────────────────

echo "==> Añadiendo TCC..."
TCC_BIN=$(command -v tcc)
cp "$TCC_BIN" "$INITRAMFS/bin/tcc"
chmod +x "$INITRAMFS/bin/tcc"
ldd "$TCC_BIN" | grep -o '/[^ ]*' | while read -r lib; do
    [ -f "$lib" ] || continue
    dest_dir="$INITRAMFS$(dirname "$lib")"
    mkdir -p "$dest_dir"
    cp -n "$lib" "$dest_dir/"
done
# TCC include dir
TCC_INC=$(find /usr/lib/tcc /usr/local/lib/tcc -maxdepth 1 -name "include" -type d 2>/dev/null | head -1)
[ -n "$TCC_INC" ] && { mkdir -p "$INITRAMFS/usr/lib/tcc"; cp -r "$TCC_INC" "$INITRAMFS/usr/lib/tcc/"; }
echo "    TCC listo: $(du -sh "$INITRAMFS/bin/tcc" | cut -f1)"

echo "==> Incluyendo musl libc..."
# Arch: headers en /usr/lib/musl/include/, libc.a en /usr/lib/musl/lib/
MUSL_INC="/usr/lib/musl/include"
MUSL_LIB="/usr/lib/musl/lib"
if [ ! -d "$MUSL_INC" ] || [ ! -d "$MUSL_LIB" ]; then
    echo "  ERROR: musl no encontrado."
    exit 1
fi
mkdir -p "$INITRAMFS/usr/lib/musl/include"
cp -r "$MUSL_INC/." "$INITRAMFS/usr/lib/musl/include/"
cp -r "$MUSL_INC/." "$INITRAMFS/usr/include/"

TCC_SYSLIB="$INITRAMFS/usr/lib"
mkdir -p "$TCC_SYSLIB/tcc"
for f in crt1.o crti.o crtn.o libc.a; do
    [ -f "$MUSL_LIB/$f" ] && cp "$MUSL_LIB/$f" "$TCC_SYSLIB/"
done
LIBTCC1=$(find /usr/lib -name "libtcc1.a" 2>/dev/null | head -1)
[ -n "$LIBTCC1" ] && cp "$LIBTCC1" "$TCC_SYSLIB/"
echo "    musl incluido: $(du -sh "$INITRAMFS/usr/lib/musl" | cut -f1)"

# ── 20. Fuentes del sistema ──────────────────────────────

echo "==> Incluyendo fuentes del sistema en initramfs..."
mkdir -p "$INITRAMFS/usr/src/zeros/shell" \
         "$INITRAMFS/usr/src/zeros/fs" \
         "$INITRAMFS/usr/src/zeros/vm" \
         "$INITRAMFS/usr/src/zeros/ai"

cp "$PROJECT/shell/shell.c"           "$INITRAMFS/usr/src/zeros/shell/"
cp "$PROJECT/shell/shell.h"           "$INITRAMFS/usr/src/zeros/shell/"
cp "$PROJECT/shell/shell_core.c"      "$INITRAMFS/usr/src/zeros/shell/"
cp "$PROJECT/shell/shell_builtins.c"  "$INITRAMFS/usr/src/zeros/shell/"
cp "$PROJECT/shell/shell_fuse.c"      "$INITRAMFS/usr/src/zeros/shell/"
cp "$PROJECT/shell/shell_readline.c"  "$INITRAMFS/usr/src/zeros/shell/"
cp "$PROJECT/shell/editor.c"          "$INITRAMFS/usr/src/zeros/shell/"
cp "$PROJECT/shell/editor.h"          "$INITRAMFS/usr/src/zeros/shell/"
cp "$PROJECT/fs/zeros_fs.h"           "$INITRAMFS/usr/src/zeros/fs/"
cp "$PROJECT/fs/zeros_mount.h"        "$INITRAMFS/usr/src/zeros/fs/"
cp "$PROJECT/fs/zeros_mount.c"        "$INITRAMFS/usr/src/zeros/fs/"
cp "$PROJECT/fs/zeros_format.c"       "$INITRAMFS/usr/src/zeros/fs/"
cp "$PROJECT/fs/zeros_populate.c"     "$INITRAMFS/usr/src/zeros/fs/"
cp "$PROJECT/fs/zeros_fuse.c"         "$INITRAMFS/usr/src/zeros/fs/"
cp "$PROJECT/fs/vfs.h"                "$INITRAMFS/usr/src/zeros/fs/"
cp "$PROJECT/fs/vfs.c"                "$INITRAMFS/usr/src/zeros/fs/"
cp "$PROJECT/fs/vfs_zeros.c"          "$INITRAMFS/usr/src/zeros/fs/"
cp "$PROJECT/fs/vfs_host.c"           "$INITRAMFS/usr/src/zeros/fs/"
cp "$PROJECT/vm/init.c"               "$INITRAMFS/usr/src/zeros/vm/"
cp "$PROJECT/vm/build.sh"             "$INITRAMFS/usr/src/zeros/vm/"
cp "$PROJECT/ai/ipc.h"                "$INITRAMFS/usr/src/zeros/ai/"
cp "$PROJECT/ai/ipc.c"                "$INITRAMFS/usr/src/zeros/ai/"
echo "    Fuentes incluidas."

# ── 21. Empaquetar initramfs ─────────────────────────────

echo "==> Empaquetando initramfs.img..."
cd "$INITRAMFS"
find . | cpio -o -H newc 2>/dev/null | gzip -9 > "$OUT_INITRAMFS"
SIZE=$(du -sh "$OUT_INITRAMFS" | cut -f1)
echo "    initramfs: $SIZE"

# ── 22. Copiar kernel del host ───────────────────────────

echo "==> Copiando kernel del host..."
KERNEL="/boot/vmlinuz-linux"
if [ ! -f "$KERNEL" ]; then
    KERNEL=$(ls /boot/vmlinuz-* 2>/dev/null | sort -V | tail -1)
fi
if [ -z "$KERNEL" ] || [ ! -f "$KERNEL" ]; then
    echo "  ERROR: no se encontró kernel en /boot/"
    exit 1
fi
cp "$KERNEL" "$OUT_KERNEL"
echo "    Kernel: $KERNEL"

# ── 23. ISO (opcional) ───────────────────────────────────

echo "==> Generando ISO para VirtualBox..."
if command -v xorriso >/dev/null 2>&1 && [ -f "/usr/lib/syslinux/bios/isolinux.bin" ]; then
    ISO_DIR="$BUILD_DIR/iso"
    rm -rf "$ISO_DIR"
    mkdir -p "$ISO_DIR/boot/syslinux"

    cp "$OUT_KERNEL"           "$ISO_DIR/boot/vmlinuz"
    cp "$OUT_INITRAMFS"        "$ISO_DIR/boot/initramfs.img"
    cp "$BUILD_DIR/zkernel.elf" "$ISO_DIR/boot/zkernel.elf"

    cp /usr/lib/syslinux/bios/isolinux.bin "$ISO_DIR/boot/syslinux/"
    for mod in ldlinux.c32 libcom32.c32 libutil.c32 menu.c32 mboot.c32; do
        [ -f "/usr/lib/syslinux/bios/$mod" ] && cp "/usr/lib/syslinux/bios/$mod" "$ISO_DIR/boot/syslinux/"
    done

    cat > "$ISO_DIR/boot/syslinux/syslinux.cfg" << 'SYSEOF'
UI menu.c32
DEFAULT zeros
PROMPT 0
TIMEOUT 50

MENU TITLE Z.E.R.O.S Boot Menu

LABEL zeros
  MENU LABEL Z.E.R.O.S (Linux + FUSE)
  LINUX /boot/vmlinuz
  INITRD /boot/initramfs.img
  APPEND console=tty0 quiet

LABEL kernel
  MENU LABEL Z.E.R.O.S Kernel (bare metal)
  KERNEL /boot/syslinux/mboot.c32
  APPEND /boot/zkernel.elf
SYSEOF

    xorriso -as mkisofs \
        -o "$OUT_ISO" \
        -b boot/syslinux/isolinux.bin \
        -c boot/syslinux/boot.cat \
        -no-emul-boot -boot-load-size 4 -boot-info-table \
        "$ISO_DIR" 2>/dev/null

    echo "    ISO generada: $(du -sh "$OUT_ISO" | cut -f1)"
else
    echo "    Saltando ISO (falta syslinux o xorriso)"
fi

# ── Listo ────────────────────────────────────────────────

echo ""
echo "==> Build completado!"
echo "    kernel:    $OUT_KERNEL"
echo "    initramfs: $OUT_INITRAMFS ($SIZE)"
echo "    disco:     $SCRIPT_DIR/disk.img"
[ -f "$OUT_ISO" ] && echo "    ISO:       $OUT_ISO"
echo ""
echo "==> Para ejecutar:"
echo "    cd $SCRIPT_DIR && ./run.sh"
echo ""
