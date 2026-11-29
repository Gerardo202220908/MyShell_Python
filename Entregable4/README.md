# VFS-URP — Entregable 4

Sistema de archivos simulado sobre un **disco virtual persistente**, con
i-nodos, bitmap, metadatos, autenticación, permisos UNIX, ACL, jerarquía de
directorios y montaje. Sistemas Operativos (IF 0702), URP, 2026-II.

## Cubrimiento de la rúbrica (20 pts)

| Criterio | Pts | Implementación |
|---|---:|---|
| FS: disco virtual, i-nodos/FAT, bloques libres, metadatos | 8 | `vfs.disk` de 128 KB (256 bloques × 512 B); superbloque; 64 i-nodos de 64 B con tipo, modo, uid, gid, nlink, tamaño, mtime/ctime, 12 punteros directos + indirecto simple y doble; bitmap de 256 bits; ACL y diario en bloques reservados |
| Seguridad: credenciales, rwx, ACL | 6 | 4 usuarios con hash FNV-1a de `salt+password` (sin texto plano); login/logout/whoami; bits `rwx` para propietario/grupo/otros; ACL por usuario (`setacl`/`getacl`); `chmod`, `chown` restringido a root; monitor de referencia que audita ALLOW/DENY en `journal` y `auditoria_seguridad.txt` |
| Directorios y montaje | 4 | `mkfs` crea `/etc`, `/home/<usuario>`, `/shared`; rutas absolutas y relativas con `.` y `..`; `cd`, `pwd`, `ls`, `mkdir`, `rmdir`, `touch`, `rm`, `ln` (enlaces duros); `mount`/`unmount`/`sync` sobre archivo contenedor |
| Demo integrada desde MyShell | 2 | El shell inicial (C y Python) incluye el comando `vfs`, que lanza el FS sin salir del shell; guion en `demo_e4.sh` y secuencia ejecutable en `demo_comandos.txt` |

## Compilación y ejecución en WSL Ubuntu

```bash
cd ~/MyShell_Python/Entregable4
make                       # gcc -Wall -Wextra -Werror -O2 -std=c11 vfs.c -o vfs
./vfs                      # consola interactiva; escriba 'help'
```

### Demostración completa (no interactiva)

```bash
make demo                  # ejecuta demo_comandos.txt y guarda demo_salida.txt
```

### Integración con el shell inicial de la entrega 1

```bash
cd ~/MyShell_Python
make -C Entregable4 integrate          # gcc -Wall -Wextra -Werror myshell.c -o myshell
./myshell
# myshell$ vfs
# (invitado)@vfs:/$ mkfs
# ...
# (invitado)@vfs:/$ exit
# myshell$ exit
```

La versión Python de MyShell (`main.py`) también despacha `vfs` como comando
integrado.

## Mapa del disco virtual

```
bloque  0        : superbloque (magic 0x56465331, geometría, libres, estado diario)
bloque  1        : bitmap de 256 bloques (1 = ocupado)
bloques 2..9     : tabla de 64 i-nodos (64 B c/u)
bloques 10..11   : ACL (4 entradas por i-nodo)
bloques 12..13   : diario de auditoría (bitácora del monitor de referencia)
bloques 14..255  : área de datos (242 bloques)
```

Un archivo de hasta 12 × 512 = 6144 B usa solo punteros directos; el
indirecto simple cubre hasta 12 + 256 × 512 = 132 KB y el indirecto doble
amplía el direccionamiento. `stat <ruta>` muestra los punteros reales.

## Usuarios de prueba

| usuario | password | uid | gid |
|---|---|---:|---:|
| root | `root123` | 0 | 0 |
| ana | `ana123` | 1000 | 1000 |
| bob | `bob123` | 1001 | 1001 |
| carla | `car123` | 1002 | 1002 |

Las credenciales se guardan como hash con salt (por ejemplo,
`ana:AN:3024AC0CF8EC1B20`); el comando `users` muestra la tabla sin revelar
passwords.

## Documentación de la entrega

En `documentacion/` se incluyen el informe técnico (`INFORME_ENTREGABLE_4.docx`
y su PDF) y la presentación (`PRESENTACION_ENTREGABLE_4.pptx`), ambos en
español y con el mismo estilo que las entregas anteriores.

## Archivos incluidos

- `vfs.c` — implementación completa del FS y del intérprete de comandos.
- `Makefile` — compilación estricta, demo, prueba y objetivo `integrate`.
- `demo_e4.sh` — guion comentado de la demostración para mostrar desde MyShell.
- `demo_comandos.txt` — secuencia exacta de 40 comandos de la demo.
- `demo_salida.txt` — evidencia de consola generada con `make demo`.
- `demo_integrada_salida.txt` — evidencia del comando `vfs` lanzado desde MyShell.
- `perm_test.txt` / `perm_out.txt` — evidencia de denegaciones y de una ACL que habilita lectura a `bob` sobre un archivo con modo `0600`.
- `smoke_test.txt`, `edge_test.txt`, `persist_test.txt`, `integration_test.txt` — pruebas de humo, indirecto simple (archivo de 7000 B), persistencia e integración.
- `vfs.disk` — disco virtual persistente (se regenera con `mkfs`).
- `auditoria_seguridad.txt` — bitácora de accesos permitidos y denegados.

## Notas de diseño

* `mkfs` formatea el contenedor y crea la jerarquía inicial. Cada operación se
  sincroniza al archivo (`write-through`), de modo que un nuevo proceso con
  `mount` recupera archivos, inodos, ACL y bitácora.
* El monitor de referencia es el único que decide ACCESS: root tiene acceso
  total; para los demás, la ACL se combina con los permisos de grupo y el
  propietario conserva sus bits altos. Las decisiones se registran.
* `chmod` lo puede hacer el propietario o root; `chown` solo root; `setacl`
  lo puede hacer el propietario o root. Esto ilustra POLA y dominios de
  protección por UID/GID.
* Los "comandos internos" (`write`, `rm`, etc.) están dentro de `vfs` para
  que el alumno vea explícitamente el camino monitor → i-nodo → bitmap →
  bloque → contenedor.
