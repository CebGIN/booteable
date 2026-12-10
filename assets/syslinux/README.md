# Binarios de referencia de SYSLINUX

Estos archivos se incrustan en el binario durante la compilación con
`tools/embed-bootloaders.py`. No se leen en tiempo de ejecución y **no** se
invoca el comando `syslinux`.

Proceden del paquete `syslinux`/`syslinux-common`
`3:6.04~git20190206.bf6db5b4+dfsg1-3ubuntu3` (Ubuntu 24.04):

| Archivo | Origen | SHA-256 |
|---|---|---|
| `mbr.bin` | `/usr/lib/syslinux/mbr/mbr.bin` | `4746f74bc9b9d3d579c41988a4a29bb7ac932ad1c70470ea779ea161eb799b64` |
| `ldlinux.vbr.bin` | `/usr/lib/syslinux/modules/bios/ldlinux.bss` | `998e59c0d9dc5f25f0dfbe8c31df177ed7a1afcba82d4d776993ce1fca3fb554` |
| `ldlinux.sys.template` | `ldlinux.sys` generado por `syslinux` sobre FAT16 | `318da7e7d1ccde470d2ef2c03dca543aeae26bc0dfd73b45b9ac25e702f21258` |
| `ldlinux.c32` | `/usr/lib/syslinux/modules/bios/ldlinux.c32` | `714faf7d286cd9d47c045c9e8dc614b509b1babc3bb39c095922974a0a62dddf` |
| `memdisk` | `/usr/lib/syslinux/memdisk` | `e60be7c7da33d6a938a016d8b1537ea29b11d0afc685217eb9ab4bac478d3623` |

`COPYING` reproduce la licencia GPL-2.0 del paquete. El proyecto no modifica los
binarios; solo reubica `ldlinux.sys` y fusiona `ldlinux.bss` sobre el BPB del
volumen en tiempo de construcción del medio.

Para actualizarlos, reemplazá los archivos y regenerá `EmbeddedSyslinux.*`
volviendo a compilar. Las suites `boot_provisioner` y los arranques QEMU de
WP12 comprueban que la plantilla conserva su firma y que el checksum se
recalcula correctamente.
