#!/bin/bash
# build.sh — Construye el initramfs de Z.E.R.O.S
#
# Salida:
#   vm/kernel.img      — kernel de Linux
#   vm/initramfs.img   — sistema base en RAM
#   vm/disk.img        — disco ZEROS persistente (solo se crea la primera vez)
#   vm/zeros.iso       — ISO arrancable para VirtualBox

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT="$SCRIPT_DIR/.."

BUILD_DIR="/tmp/zeros_vm_build"
INITRAMFS="$BUILD_DIR/initramfs"

mkdir -p "$BUILD_DIR"
# Borrar binarios compilados para forzar recompilación limpia
rm -f "$BUILD_DIR"/k_*.o "$BUILD_DIR"/zkernel.elf \
      "$BUILD_DIR/zeros_format" "$BUILD_DIR/zeros_populate" \
      "$BUILD_DIR/update" "$BUILD_DIR/upgrade" \
      "$BUILD_DIR/zeros_shell_update" "$BUILD_DIR/zeros_fuse" \
      "$BUILD_DIR/zeros" "$BUILD_DIR/init"

OUT_INITRAMFS="$SCRIPT_DIR/initramfs.img"
OUT_KERNEL="$SCRIPT_DIR/kernel.img"
OUT_ISO="$SCRIPT_DIR/zeros.iso"

echo "==> Comprobando dependencias del kernel..."
if ! command -v nasm >/dev/null; then
    echo "  ERROR: nasm no encontrado. Ejecuta: sudo apt-get install -y nasm"
    exit 1
fi
SKIP_ZKERNEL=0
if ! echo 'int main(){return 0;}' | gcc -m32 -x c - -o /dev/null 2>/dev/null; then
    echo "  AVISO: sin soporte -m32 (gcc-multilib). El kernel bare-metal está CONGELADO"
    echo "         (kernel/FROZEN.md) y run.sh no lo usa — se saltará su compilación."
    SKIP_ZKERNEL=1
fi

echo "==> Compilando kernel bare metal (i386, arch/x86)..."
# NOTA: sección CONGELADA (kernel/FROZEN.md). run.sh usa kernel.img (bzImage de
# Arch); el zkernel.elf es experimental. Si gcc lo estrangula, el build sigue.
KARCH="$PROJECT/kernel/arch/x86"
KROOT="$PROJECT/kernel"
KCFLAGS="-m32 -ffreestanding -nostdlib -fno-stack-protector -Wall -Wextra"

if [ "$SKIP_ZKERNEL" = "1" ]; then
    echo "    (saltado: sin -m32)"
else
ZKERNEL_OK=1
nasm -f elf32 "$KARCH/boot.s"      -o "$BUILD_DIR/k_boot.o" || ZKERNEL_OK=0
nasm -f elf32 "$KARCH/gdt_flush.s" -o "$BUILD_DIR/k_gdt_flush.o" || ZKERNEL_OK=0
nasm -f elf32 "$KARCH/isr.s"       -o "$BUILD_DIR/k_isr.o" || ZKERNEL_OK=0

for src in "$KARCH/console.c" "$KARCH/gdt.c" "$KARCH/idt.c" \
           "$KARCH/pic.c"     "$KARCH/paging.c" "$KARCH/timer.c" \
           "$KARCH/pci.c"     "$KARCH/ahci.c" "$KARCH/disk.c" \
           "$KARCH/keyboard.c" "$KARCH/input.c" "$KARCH/arch.c" \
           "$KROOT/pmm.c"     "$KROOT/heap.c" "$KROOT/scheduler.c" \
           "$KROOT/kstring.c" "$KROOT/kzeros.c" "$KROOT/keditor.c" "$KROOT/kshell.c" "$KROOT/kernel.c"; do
    base=$(basename "$src" .c)
    gcc $KCFLAGS -I"$KROOT" -I"$KARCH" -I"$PROJECT/fs" -c "$src" -o "$BUILD_DIR/k_${base}.o" || ZKERNEL_OK=0
done

if [ "$ZKERNEL_OK" = "1" ]; then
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
else
    echo "    (zkernel sin regenerar — congélalo o revisa los errores de gcc)"
fi
fi  # SKIP_ZKERNEL

echo "==> Compilando init (estático)..."
gcc -Wall -Wextra -std=c11 -static \
    -o "$BUILD_DIR/init" \
    "$SCRIPT_DIR/init.c" 2>/dev/null || {
    mkdir -p "$BUILD_DIR"
    gcc -Wall -Wextra -std=c11 -static \
        -o "$BUILD_DIR/init" \
        "$SCRIPT_DIR/init.c"
}

echo "==> Compilando shell (dinámica; sus libs se copian al initramfs)..."
# Nota: estática era posible en Debian (libreadline.a); Arch solo lleva .so.
# Dinámica + copia de librerías = funciona en ambas distros.
cd "$PROJECT/shell"
# Lista idéntica a la del Makefile raíz (v0.5 modular)
gcc -Wall -Wextra -std=c11 -I../fs \
    -o "$BUILD_DIR/zeros" \
    shell.c shell_core.c shell_builtins.c shell_fuse.c shell_readline.c \
    shell_tui.c shell_tui_status.c shell_tui_panels.c shell_tui_config.c \
    editor.c \
    ../fs/vfs.c ../fs/vfs_zeros.c ../fs/vfs_host.c \
    ../fs/zeros_mount.c \
    -lreadline -lncursesw

echo "==> Compilando zeros_format (estático)..."
cd "$PROJECT/fs"
gcc -Wall -Wextra -std=c11 -static \
    -o "$BUILD_DIR/zeros_format" \
    zeros_format.c

echo "==> Compilando zeros_populate (estático)..."
cd "$PROJECT/fs"
gcc -Wall -Wextra -std=c11 -static \
    -o "$BUILD_DIR/zeros_populate" \
    zeros_populate.c zeros_mount.c

echo "==> Compilando update (estático)..."
cd "$PROJECT/fs"
gcc -Wall -Wextra -std=c11 -static \
    -o "$BUILD_DIR/update" \
    zeros_update.c zeros_mount.c

echo "==> Compilando upgrade (estático)..."
cd "$PROJECT/fs"
gcc -Wall -Wextra -std=c11 -static \
    -o "$BUILD_DIR/upgrade" \
    zeros_upgrade.c zeros_mount.c

echo "==> Compilando zeros_shell_update (estático)..."
cd "$PROJECT/fs"
gcc -Wall -Wextra -std=c11 -static \
    -o "$BUILD_DIR/zeros_shell_update" \
    zeros_shell_update.c

echo "==> Compilando zeros_fuse (dinámico, libfuse3)..."
cd "$PROJECT/fs"
if pkg-config fuse3 --exists 2>/dev/null; then
    FUSE_CFLAGS=$(pkg-config fuse3 --cflags)
    FUSE_LIBS=$(pkg-config fuse3 --libs)
    gcc -Wall -Wextra -std=c11 -I. $FUSE_CFLAGS \
        -o "$BUILD_DIR/zeros_fuse" \
        zeros_fuse.c zeros_mount.c \
        $FUSE_LIBS
    echo "    zeros_fuse compilado."
else
    echo "  ERROR: libfuse3-dev no encontrado. Ejecuta: sudo apt-get install -y libfuse3-dev"
    exit 1
fi

echo "==> Copiando binario de la shell al repo para distribución..."
mkdir -p "$PROJECT/bin"
cp "$BUILD_DIR/zeros" "$PROJECT/bin/zeros"
echo "    $PROJECT/bin/zeros actualizado — haz commit+push para distribuirlo."

echo "==> Preparando disco ZEROS..."
cd "$PROJECT/fs"
if [ ! -f "$SCRIPT_DIR/disk.img" ]; then
    echo "    Primera vez — formateando disco nuevo (8 MB)..."
    "$BUILD_DIR/zeros_format" "$SCRIPT_DIR/disk.img" 8M
else
    echo "    Disco existente conservado (los datos persisten)."
fi

echo "==> Buscando BusyBox estático..."
BUSYBOX_BIN=$(command -v busybox-static 2>/dev/null || command -v busybox 2>/dev/null || true)
if [ -z "$BUSYBOX_BIN" ]; then
    echo "    No encontrado — instala con: sudo apt-get install -y busybox-static"
    exit 1
fi
if ! file "$BUSYBOX_BIN" | grep -q "statically linked"; then
    echo "    El busybox del sistema no es estático — instala busybox-static"
    exit 1
fi
echo "    Usando: $BUSYBOX_BIN"

echo "==> Construyendo initramfs en $INITRAMFS..."
rm -rf "$INITRAMFS"
mkdir -p "$INITRAMFS"/{bin,dev,proc,sys,tmp,disk,usr/include}

cp "$BUILD_DIR/init"            "$INITRAMFS/init"
cp "$BUILD_DIR/zeros"           "$INITRAMFS/bin/zeros"
cp "$BUILD_DIR/zeros_format"    "$INITRAMFS/bin/zeros_format"
cp "$BUILD_DIR/zeros_populate"  "$INITRAMFS/bin/zeros_populate"
cp "$BUILD_DIR/update"             "$INITRAMFS/bin/update"
cp "$BUILD_DIR/upgrade"            "$INITRAMFS/bin/upgrade"
cp "$BUILD_DIR/zeros_shell_update" "$INITRAMFS/bin/zeros_shell_update"
cp "$BUILD_DIR/zeros_fuse"         "$INITRAMFS/bin/zeros_fuse"
cp "$BUSYBOX_BIN"                  "$INITRAMFS/bin/busybox"

chmod +x "$INITRAMFS/init"
chmod +x "$INITRAMFS/bin/zeros"
chmod +x "$INITRAMFS/bin/zeros_format"
chmod +x "$INITRAMFS/bin/zeros_populate"
chmod +x "$INITRAMFS/bin/update"
chmod +x "$INITRAMFS/bin/upgrade"
chmod +x "$INITRAMFS/bin/zeros_shell_update"
chmod +x "$INITRAMFS/bin/zeros_fuse"
chmod +x "$INITRAMFS/bin/busybox"

echo "==> Incluyendo fuentes del sistema en initramfs..."
# Las fuentes se guardan en /usr/src/zeros/ (NO en /sys/src/ porque
# init monta sysfs sobre /sys nada más arrancar, tapando ese árbol).
# init.c las copia al disco ZEROS tras el primer formato, bajo /sys/src/.
mkdir -p "$INITRAMFS/usr/src/zeros/shell" \
         "$INITRAMFS/usr/src/zeros/fs" \
         "$INITRAMFS/usr/src/zeros/vm"

cp "$PROJECT/shell/shell.c"        "$INITRAMFS/usr/src/zeros/shell/"
cp "$PROJECT/shell/editor.c"       "$INITRAMFS/usr/src/zeros/shell/"
cp "$PROJECT/shell/editor.h"       "$INITRAMFS/usr/src/zeros/shell/"
cp "$PROJECT/fs/zeros_fs.h"        "$INITRAMFS/usr/src/zeros/fs/"
cp "$PROJECT/fs/zeros_mount.h"     "$INITRAMFS/usr/src/zeros/fs/"
cp "$PROJECT/fs/zeros_mount.c"     "$INITRAMFS/usr/src/zeros/fs/"
cp "$PROJECT/fs/zeros_format.c"    "$INITRAMFS/usr/src/zeros/fs/"
cp "$PROJECT/fs/zeros_populate.c"  "$INITRAMFS/usr/src/zeros/fs/"
cp "$PROJECT/fs/zeros_fuse.c"      "$INITRAMFS/usr/src/zeros/fs/"
cp "$PROJECT/vm/init.c"            "$INITRAMFS/usr/src/zeros/vm/"
cp "$PROJECT/vm/build.sh"          "$INITRAMFS/usr/src/zeros/vm/"
echo "    Fuentes incluidas."

echo "==> Creando symlinks de BusyBox..."
for tool in sh ash make find grep sed awk cut sort uniq \
            head tail wc diff cp mv ln chmod echo printf \
            sleep true false test uname dmesg loadkmap \
            ifconfig route ping wget fbset stty ls clear lsmod modprobe insmod; do
    if "$BUSYBOX_BIN" --list 2>/dev/null | grep -qx "$tool"; then
        ln -sf /bin/busybox "$INITRAMFS/bin/$tool"
    fi
done

echo "==> Copiando módulos de almacenamiento del kernel..."
# El kernel de Ubuntu compila ahci, virtio_blk, etc. como módulos.
# Los copiamos al initramfs para poder cargarlos con insmod en arranque.
KVER=$(ls /lib/modules/ | sort -V | tail -1)
KMOD="/lib/modules/$KVER"
mkdir -p "$INITRAMFS/lib/modules"

# Módulos necesarios: SATA (VirtualBox), IDE (VirtualBox), VirtIO (QEMU), FUSE
for name in scsi_mod libata libahci ahci ata_piix sd_mod virtio virtio_blk e1000 fuse; do
    # Busca el .ko con cualquier extensión de compresión
    found=$(find "$KMOD" \
        \( -name "${name}.ko" -o -name "${name}.ko.gz" -o -name "${name}.ko.zst" \) \
        2>/dev/null | head -1)
    if [ -z "$found" ]; then
        echo "    (no encontrado: $name — puede estar compilado en el kernel)"
        continue
    fi
    # Descomprimir según extensión y copiar como .ko plano
    case "$found" in
        *.ko.gz)  zcat "$found" > "$INITRAMFS/lib/modules/${name}.ko" ;;
        *.ko.zst) zstd -d -q "$found" -o "$INITRAMFS/lib/modules/${name}.ko" ;;
        *)        cp "$found" "$INITRAMFS/lib/modules/${name}.ko" ;;
    esac
    echo "    $name ($(du -sh "$INITRAMFS/lib/modules/${name}.ko" | cut -f1))"
done

echo "==> Añadiendo módulos GPU (virtio-gpu → fbcon 1024x768)..."
KVER=$(basename /lib/modules/* | grep arch | head -1)
GPU_SRC="/lib/modules/$KVER/kernel/drivers/gpu"
GPU_DST="$INITRAMFS/lib/modules/gpu"
mkdir -p "$GPU_DST"
DMA_BUF=$(find /lib/modules/$KVER -name "virtio_dma_buf.ko.zst" 2>/dev/null | grep -v build | head -1)
for ko in "$GPU_SRC/drm/virtio/virtio-gpu.ko.zst" "$DMA_BUF"; do
    [ -f "$ko" ] || continue
    base=$(basename "$ko" .zst)
    if [ "${ko##*.}" = "zst" ]; then zstd -d -q "$ko" -o "$GPU_DST/$base" 2>/dev/null;
    else cp "$ko" "$GPU_DST/$base"; fi
    echo "    $base ($(du -sh "$GPU_DST/$base" | cut -f1))"
done

echo "==> Añadiendo curl (descargas HTTPS)..."
CURL_BIN=$(command -v curl 2>/dev/null || true)
if [ -z "$CURL_BIN" ]; then
    echo "  ERROR: curl no encontrado (pacman -S curl / apt-get install curl)"
    exit 1
fi
cp "$CURL_BIN" "$INITRAMFS/bin/curl"
chmod +x "$INITRAMFS/bin/curl"
ldd "$CURL_BIN" | grep -o '/[^ ]*' | while read -r lib; do
    [ -f "$lib" ] || continue
    dest_dir="$INITRAMFS$(dirname "$lib")"
    mkdir -p "$dest_dir"
    cp -n "$lib" "$dest_dir/"
done
echo "    curl listo: $(du -sh "$INITRAMFS/bin/curl" | cut -f1)"

echo "    Copiando librerías de la shell (readline, ncurses, glibc)..."
ldd "$BUILD_DIR/zeros" | grep -o '/[^ ]*' | while read -r lib; do
    [ -f "$lib" ] || continue
    dest_dir="$INITRAMFS$(dirname "$lib")"
    mkdir -p "$dest_dir"
    cp -n "$lib" "$dest_dir/"
done

echo "==> Añadiendo zeros_fuse y FUSE runtime..."
# fusermount3: necesario para que FUSE pueda desmontar el filesystem
FUSERMOUNT=$(command -v fusermount3 2>/dev/null || command -v fusermount 2>/dev/null || true)
if [ -n "$FUSERMOUNT" ]; then
    cp "$FUSERMOUNT" "$INITRAMFS/bin/$(basename "$FUSERMOUNT")"
    chmod +x "$INITRAMFS/bin/$(basename "$FUSERMOUNT")"
    # Si fusermount3 tiene setuid en el host, respetar el bit
    [ -u "$FUSERMOUNT" ] && chmod u+s "$INITRAMFS/bin/$(basename "$FUSERMOUNT")"
    echo "    $(basename "$FUSERMOUNT") copiado."
else
    echo "    Aviso: fusermount3 no encontrado (pacman -S fuse3)"
fi
# Librerías dinámicas de zeros_fuse (libfuse3.so, libc, etc.)
echo "    Copiando librerías de zeros_fuse..."
ldd "$BUILD_DIR/zeros_fuse" | grep -o '/[^ ]*' | while read -r lib; do
    [ -f "$lib" ] || continue
    dest_dir="$INITRAMFS$(dirname "$lib")"
    mkdir -p "$dest_dir"
    cp -n "$lib" "$dest_dir/"
done
echo "    FUSE runtime listo."

echo "==> Añadiendo readline y ncurses (para recompilar la shell con TCC)..."
# Headers — TCC los necesita para compilar shell.c
[ -d /usr/include/readline ] && cp -r /usr/include/readline "$INITRAMFS/usr/include/"
for h in ncurses.h curses.h term.h termcap.h; do
    [ -f "/usr/include/$h" ] && cp "/usr/include/$h" "$INITRAMFS/usr/include/"
done
[ -d /usr/include/ncursesw ] && cp -r /usr/include/ncursesw "$INITRAMFS/usr/include/"

# Librerías estáticas — TCC compila con -static, necesita .a no .so
SYSLIB="$INITRAMFS/usr/lib/x86_64-linux-gnu"
mkdir -p "$SYSLIB"
missing_static=""
for libname in readline ncurses tinfo; do
    found=""
    for dir in /usr/lib/x86_64-linux-gnu /usr/lib /usr/local/lib; do
        [ -f "$dir/lib${libname}.a" ] && { found="$dir/lib${libname}.a"; break; }
    done
    if [ -n "$found" ]; then
        cp -n "$found" "$SYSLIB/"
        echo "    lib${libname}.a: $(du -sh "$found" | cut -f1)"
    else
        missing_static="$missing_static lib${libname}"
    fi
done
if [ -n "$missing_static" ]; then
    echo "    Aviso: faltan libs estáticas: $missing_static"
    echo "    (pacman -S ncurses readline / apt-get install lib${missing_static}-dev)"
fi
echo "    readline y ncurses listos."

echo "==> Copiando terminfo (ncurses lo necesita para la TUI)..."
mkdir -p "$INITRAMFS/usr/share/terminfo"
# TERM=linux (VGA) y vt100 (serie): entradas mínimas para que la TUI arranque
for sub in l v; do
    [ -d "/usr/share/terminfo/$sub" ] && cp -r "/usr/share/terminfo/$sub" "$INITRAMFS/usr/share/terminfo/"
done
echo "    terminfo listo: $(du -sh "$INITRAMFS/usr/share/terminfo" 2>/dev/null | cut -f1)"

echo "==> Fuente 8px para consola 80×50 (el doble de líneas)..."
SETFONT_BIN=$(command -v setfont 2>/dev/null || true)
if [ -n "$SETFONT_BIN" ]; then
    cp "$SETFONT_BIN" "$INITRAMFS/bin/setfont"
    chmod +x "$INITRAMFS/bin/setfont"
    ldd "$SETFONT_BIN" | grep -o '/[^ ]*' | while read -r lib; do
        [ -f "$lib" ] || continue
        dest_dir="$INITRAMFS$(dirname "$lib")"
        mkdir -p "$dest_dir"
        cp -n "$lib" "$dest_dir/"
    done
    echo "    setfont real copiado (el de busybox no redimensiona)"
fi
# SOLO fuentes de 512 glifos con tabla Unicode verificada: una fuente de
# 256 glifos sin │ ─ produce "errores gráficos" que no son reales.
FONT8=""
for cand in LatArCyrHeb-08.psfu.gz; do
    [ -f "/usr/share/kbd/consolefonts/$cand" ] && { FONT8="/usr/share/kbd/consolefonts/$cand"; break; }
done
if [ -z "$FONT8" ]; then
    echo "  ERROR: no hay fuente 512-glifos (LatArCyrHeb-08) en /usr/share/kbd/consolefonts"
    echo "         La consola queda en el default 80×25 con símbolos ASCII."
else
    mkdir -p "$INITRAMFS/share/fonts"
    zcat "$FONT8" > "$INITRAMFS/share/fonts/consolefont.psfu"
    # Validación: 512 glifos + tabla Unicode (formato texto de kbd) con lo necesario
    if python3 - "$INITRAMFS/share/fonts/consolefont.psfu" << 'PYVAL'
import sys, struct
d = open(sys.argv[1], 'rb').read()
hdrsize, flags, length, charsize, height, width = struct.unpack('<6I', d[8:32])
ok_hdr = length == 512 and charsize == 8
t = d[hdrsize + length*charsize:]
texto = t.decode('utf-8', errors='ignore')
necesarios = ['\u2502', '\u2500', '\u250c', '\u00e1', '\u00fa', '\u00f1']
ok_tabla = all(ch in texto for ch in necesarios)
if not (ok_hdr and ok_tabla):
    print(f"VALIDACION_FALLO glifos={length} tabla={'ok' if ok_tabla else 'incompleta'}")
    sys.exit(1)
print("VALIDACION_OK 512 glifos, tabla Unicode con caja+acentos")
PYVAL
    then
        echo "    fuente verificada: $(basename "$FONT8") (512 glifos, 80×50)"
    else
        rm -f "$INITRAMFS/share/fonts/consolefont.psfu"
        echo "  ERROR: la fuente no pasa la validación (512 glifos + símbolos) — no se instala"
    fi
fi  # [ -z FONT8 ]

echo "==> Copiando certificados CA (HTTPS)..."
mkdir -p "$INITRAMFS/etc/ssl/certs"
CA_BUNDLE=""
for ca in /etc/ssl/certs/ca-certificates.crt \
          /etc/pki/tls/certs/ca-bundle.crt; do
    [ -f "$ca" ] && { CA_BUNDLE="$ca"; break; }
done
if [ -n "$CA_BUNDLE" ]; then
    cp "$CA_BUNDLE" "$INITRAMFS/etc/ssl/certs/ca-certificates.crt"
    echo "    CA bundle: $(du -sh "$INITRAMFS/etc/ssl/certs/ca-certificates.crt" | cut -f1)"
else
    echo "    Aviso: no se encontró bundle CA — HTTPS puede fallar"
fi

echo "==> Creando script DHCP (udhcpc)..."
mkdir -p "$INITRAMFS/usr/share/udhcpc"
cat > "$INITRAMFS/usr/share/udhcpc/default.script" << 'EOF'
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
EOF
chmod +x "$INITRAMFS/usr/share/udhcpc/default.script"
echo "    Script DHCP listo."

echo "==> Generando mapa de teclado español..."
mkdir -p "$INITRAMFS/etc"
ES_KMAP=$(find /usr/share/keymaps /usr/share/kbd/keymaps \
               -name "es.kmap.gz" -o -name "es.map.gz" 2>/dev/null | head -1)
if [ -n "$ES_KMAP" ]; then
    zcat "$ES_KMAP" | loadkeys --bkeymap > "$INITRAMFS/etc/es.bkmap" 2>/dev/null \
        && echo "    Keymap español generado." \
        || echo "    Aviso: no se pudo generar el keymap."
else
    echo "    Aviso: keymap español no encontrado."
fi

echo "==> Añadiendo TCC (compilador de C)..."
TCC_BIN=$(command -v tcc 2>/dev/null || true)
if [ -z "$TCC_BIN" ]; then
    echo "  ERROR: tcc no encontrado (pacman -S tcc)"
    exit 1
fi
cp "$TCC_BIN" "$INITRAMFS/bin/tcc"
chmod +x "$INITRAMFS/bin/tcc"

echo "    Copiando librerías dinámicas de tcc..."
ldd "$TCC_BIN" | grep -o '/[^ ]*' | while read -r lib; do
    [ -f "$lib" ] || continue
    dest_dir="$INITRAMFS$(dirname "$lib")"
    mkdir -p "$dest_dir"
    cp -n "$lib" "$dest_dir/"
done

TCC_INC=$(find /usr/lib/tcc /usr/local/lib/tcc -maxdepth 1 -name "include" -type d 2>/dev/null | head -1)
[ -n "$TCC_INC" ] && { mkdir -p "$INITRAMFS/usr/lib/tcc"; cp -r "$TCC_INC" "$INITRAMFS/usr/lib/tcc/"; }

echo "    TCC listo: $(du -sh "$INITRAMFS/bin/tcc" | cut -f1)"

echo "==> Incluyendo musl libc (librería estándar C)..."
MUSL_INC=$(find /usr/include -maxdepth 1 -name "*-linux-musl" -type d 2>/dev/null | head -1)
MUSL_LIB=$(find /usr/lib     -maxdepth 1 -name "*-linux-musl" -type d 2>/dev/null | head -1)
[ -z "$MUSL_INC" ] && [ -d /usr/lib/musl/include ] && MUSL_INC=/usr/lib/musl/include # layout Arch
[ -z "$MUSL_LIB" ] && [ -d /usr/lib/musl/lib  ] && MUSL_LIB=/usr/lib/musl/lib    # layout Arch
if [ -z "$MUSL_INC" ] || [ -z "$MUSL_LIB" ]; then
    echo "  ERROR: musl no encontrado (pacman -S musl / apt-get install musl-dev)"
    exit 1
fi
mkdir -p "$INITRAMFS/usr/lib/musl/include"
cp -r "$MUSL_INC/." "$INITRAMFS/usr/lib/musl/include/"
# TCC calcula su include dir como ../lib/tcc/include relativo a su binario.
# Como está en /bin/tcc busca /lib/tcc/include, no /usr/lib/tcc/include.
# Copiar musl headers a /usr/include (path estándar que TCC siempre busca)
# garantiza que stdio.h se encuentre independientemente de la ubicación de TCC.
cp -r "$MUSL_INC/." "$INITRAMFS/usr/include/"

# El tcc de Arch busca el crt en /usr/lib64 (no hace caso del -B para el crt)
for dst in "$INITRAMFS/usr/lib64" "$INITRAMFS/usr/lib/x86_64-linux-gnu"; do
    mkdir -p "$dst"
    for f in crt1.o crti.o crtn.o libc.a; do
        [ -f "$MUSL_LIB/$f" ] && cp "$MUSL_LIB/$f" "$dst/"
    done
    LIBTCC1=$(find /usr/lib/tcc /usr/lib -maxdepth 2 -name "libtcc1.a" 2>/dev/null | head -1)
    [ -n "$LIBTCC1" ] && cp "$LIBTCC1" "$dst/"
done
echo "    musl incluido: $(du -sh "$INITRAMFS/usr/lib/musl" | cut -f1)"

echo "==> Empaquetando initramfs.img..."
cd "$INITRAMFS"
TMP_IMG="$BUILD_DIR/initramfs_tmp.img"
find . | cpio -o -H newc 2>/dev/null | gzip -9 > "$TMP_IMG"
rm -f "$OUT_INITRAMFS" 2>/dev/null || true
dd if="$TMP_IMG" of="$OUT_INITRAMFS" bs=1M 2>/dev/null
rm -f "$TMP_IMG"

echo "==> Copiando kernel..."
KERNEL=$(ls /boot/vmlinuz-* 2>/dev/null | sort -V | tail -1)
if [ -n "$KERNEL" ] && [ -r "$KERNEL" ]; then
    cp "$KERNEL" "$OUT_KERNEL"
elif [ -n "$KERNEL" ]; then
    sudo cp "$KERNEL" "$OUT_KERNEL" 2>/dev/null \
        || echo "    Aviso: kernel.img sin actualizar (sin permisos para $KERNEL; se mantiene el anterior)"
    sudo chmod 644 "$OUT_KERNEL" 2>/dev/null || true
else
    echo "    Aviso: no hay /boot/vmlinuz-* visible; se mantiene el kernel.img anterior"
fi

# ── ISO arrancable para VirtualBox ───────────────────────────
# Usa syslinux/isolinux como bootloader para arrancar kernel + initramfs.
# VirtualBox no tiene equivalente al -kernel de QEMU, necesita un bootloader.
echo "==> Generando ISO para VirtualBox..."
if ! command -v xorriso >/dev/null; then
    echo "    Falta xorriso (pacman -S xorriso / apt-get install xorriso isolinux syslinux-common)."
    echo "    Saltando generación de ISO."
else
    ISO_DIR="$BUILD_DIR/iso"
    rm -rf "$ISO_DIR"
    mkdir -p "$ISO_DIR/boot/syslinux"

    # Kernel Linux e initramfs
    cp "$OUT_KERNEL"           "$ISO_DIR/boot/vmlinuz"
    cp "$OUT_INITRAMFS"        "$ISO_DIR/boot/initramfs.img"
    # Kernel bare metal
    cp "$BUILD_DIR/zkernel.elf" "$ISO_DIR/boot/zkernel.elf"

    # Bootloader syslinux (rutas fijas en Ubuntu)
    # Debian: /usr/lib/ISOLINUX · Arch: /usr/lib/syslinux/bios
    ISOLINUX_BIN=$(find /usr/lib/ISOLINUX /usr/lib/syslinux/bios -name "isolinux.bin" 2>/dev/null | head -1)
    SYSLINUX_DIR="/usr/lib/syslinux/modules/bios"

    cp "$ISOLINUX_BIN" "$ISO_DIR/boot/syslinux/"
    for mod in ldlinux.c32 libcom32.c32 libutil.c32 menu.c32 mboot.c32; do
        [ -f "$SYSLINUX_DIR/$mod" ] && cp "$SYSLINUX_DIR/$mod" "$ISO_DIR/boot/syslinux/"
    done

    # Configuración del bootloader — menú con dos entradas
    cat > "$ISO_DIR/boot/syslinux/syslinux.cfg" << 'EOF'
UI menu.c32
DEFAULT zeros
PROMPT 0
TIMEOUT 50

MENU TITLE Z.E.R.O.S Boot Menu

LABEL zeros
  MENU LABEL Z.E.R.O.S (Linux + FUSE)
  LINUX /boot/vmlinuz
  INITRD /boot/initramfs.img
  APPEND console=tty0 quiet vga=0x316 fbcon=scrollback:128k

LABEL kernel
  MENU LABEL Z.E.R.O.S Kernel (bare metal)
  KERNEL /boot/syslinux/mboot.c32
  APPEND /boot/zkernel.elf
EOF

    # Construir ISO
    TMP_ISO="$BUILD_DIR/zeros_tmp.iso"
    xorriso -as mkisofs \
        -o "$TMP_ISO" \
        -b boot/syslinux/isolinux.bin \
        -c boot/syslinux/boot.cat \
        -no-emul-boot -boot-load-size 4 -boot-info-table \
        "$ISO_DIR" 2>/dev/null

    rm -f "$OUT_ISO" 2>/dev/null || true
    dd if="$TMP_ISO" of="$OUT_ISO" bs=1M 2>/dev/null
    rm -f "$TMP_ISO"

    echo "    ISO generada: $(du -sh "$OUT_ISO" | cut -f1)"
fi

SIZE=$(du -sh "$OUT_INITRAMFS" | cut -f1)
echo ""
echo "==> Listo!"
echo "    kernel:    $OUT_KERNEL"
echo "    initramfs: $OUT_INITRAMFS ($SIZE)"
echo "    disco:     $SCRIPT_DIR/disk.img"
[ -f "$OUT_ISO" ] && echo "    ISO:       $OUT_ISO"
echo ""
echo "==> VirtualBox — configuración de la VM:"
echo "    1. Nueva VM: Linux 64-bit, 256 MB RAM, sin disco duro"
echo "    2. Almacenamiento → Controlador IDE → añadir zeros.iso como CD"
echo "    3. Almacenamiento → Controlador SATA → añadir disco existente → disk.img"
echo "       (Tipo: AHCI/Normal — NO VirtIO — formato: RAW)"
echo "    4. Sistema → Orden de arranque: CD primero"
echo ""
