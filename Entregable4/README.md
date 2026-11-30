# VFS-URP — Entregable 4

Sistema de archivos simulado sobre un **disco virtual persistente**, con
i-nodos, bitmap, metadatos, autenticación, permisos UNIX, ACL, jerarquía de
directorios y montaje. Sistemas Operativos (IF 0702), URP, 2026-II.

## Cubrimiento de la rúbrica (20 pts)

| Criterio | Pts | Implementación |
|---|---:|---|
| FS: disco virtual, i-nodos/FAT, bloques libres, metadatos | 8 | `vfs.disk` de 128 KB (256 bloques × 512 B); superbloque; 64 i-nodos de 64 B con tipo, modo, uid, gid, nlink, tamaño, mtime/ctime, 12 punteros directos + indirecto simple y doble; bitmap de 256 bits; ACL y bitácora en bloques reservados; verificación de espacio antes de escribir (disco lleno no corrompe ni se cae) |
| Seguridad: credenciales, rwx, ACL | 6 | 4 usuarios con hash FNV-1a de `salt+password` (sin texto plano); login/logout/whoami; bits `rwx` propietario/grupo/otros; ACL por usuario (`setacl`/`getacl`, puede conceder y restringir); **permiso `x` exigido en cada directorio recorrido**; `chmod`/`setacl` solo propietario o root; `chown` solo root; **sticky bit en `/shared`**; monitor de referencia que audita ALLOW/DENY sin límite en `auditoria_seguridad.txt` y en el diario circular `journal` |
| Directorios y montaje | 4 | `mkfs` crea `/etc`, `/home/<usuario>`, `/shared`; rutas absolutas y relativas con `.` y `..`; `cd`, `pwd`, `ls`, `mkdir`, `rmdir`, `touch`, `rm`, `ln` (enlaces duros); `mount`/`unmount`/`sync` sobre archivo contenedor |
| Demo integrada desde MyShell | 2 | El shell inicial (C y Python) incluye el comando `vfs`, que lanza el FS sin salir del shell; guion en `demo_e4.sh` y secuencia ejecutable de 51 comandos en `demo_comandos.txt` |

## Compilación y ejecución en WSL Ubuntu

```bash
cd ~/MyShell_Python/Entregable4
make                       # gcc -Wall -Wextra -Werror -O2 -std=c11 vfs.c -o vfs
./vfs                      # consola interactiva; escriba 'help'
```

### Demostración y pruebas

```bash
make demo                  # ejecuta demo_comandos.txt y guarda demo_salida.txt
make regresion             # 26 comprobaciones automáticas (seguridad, bitácora, disco lleno...)
make evidencia             # regenera smoke/edge/perm/demo/persist *_out.txt
```

### Integración con el shell inicial de la entrega 1

```bash
cd ~/MyShell_Python
make -C Entregable4 integrate          # compila myshell con el comando 'vfs'
./myshell
# myshell$ vfs
# (invitado)@vfs:/$ mkfs
# ...
# (invitado)@vfs:/$ exit
# myshell$ exit
```

La versión Python de MyShell (`main.py`) también despacha `vfs` como comando integrado.

## Mapa del disco virtual

```
bloque  0        : superbloque (magic 0x56465331, geometría, libres)
bloque  1        : bitmap de 256 bloques (1 = ocupado)
bloques 2..9     : tabla de 64 i-nodos (64 B c/u)
bloques 10..11   : ACL (4 entradas por i-nodo)
bloques 12..19   : bitácora de auditoría (diario circular, ~57 eventos)
bloques 20..255  : área de datos (236 bloques)
```

Un archivo de hasta 12 × 512 = 6144 B usa solo punteros directos; el
indirecto simple cubre hasta 12 + 256 bloques. El indirecto doble está
implementado, pero con 236 bloques de datos el disco se llena antes de
necesitarlo (limitación documentada). `stat <ruta>` muestra los punteros reales.

## Modelo de protección

Orden de evaluación del monitor de referencia:
**root** (acceso total) → **propietario** (bits de usuario) → **entrada ACL del
usuario** (reemplaza a grupo/otros; puede ser `---` para denegar) → **grupo** → **otros**.

* Para resolver una ruta se exige `x` sobre **todos** los directorios recorridos,
  incluido el que contiene el último componente (como en UNIX).
* `chmod` y `setacl`: propietario o root. `chown`: solo root. Un invitado (sin
  login) no puede ejecutar ninguno.
* Crear/eliminar entradas exige `w+x` sobre el directorio. En directorios con
  sticky bit (`/shared`, modo `1777`) solo root, el dueño del directorio o el
  dueño del archivo pueden eliminar.
* Las denegaciones no revelan si un archivo existe (el permiso se comprueba
  antes que "ya existe").
* Toda decisión se registra (`journal`, `auditoria_seguridad.txt`). El recorrido
  de ruta exitoso no se registra; sus denegaciones sí.

## Usuarios de prueba

| usuario | password | uid | gid |
|---|---|---:|---:|
| root | `root123` | 0 | 0 |
| ana | `ana123` | 1000 | 1000 |
| bob | `bob123` | 1001 | 1001 |
| carla | `car123` | 1002 | 1002 |

Las credenciales se guardan como hash con salt (por ejemplo,
`ana:AN:3024AC0CF8EC1B20`); el comando `users` muestra la tabla sin revelar
passwords. **Limitaciones:** FNV-1a no es un hash criptográfico y los usuarios
están definidos en el código; es una simulación didáctica.

## Archivos incluidos

- `vfs.c` — implementación completa del FS y del intérprete de comandos.
- `Makefile` — compilación estricta, demo, pruebas, regresión, evidencia e `integrate`.
- `run_regresion.sh` — 26 pruebas automáticas con un caso por cada fallo corregido.
- `demo_e4.sh` / `demo_comandos.txt` — guion y secuencia exacta de la demo (51 comandos).
- `demo_salida.txt`, `demo_integrada_salida.txt` — evidencia de la demo y de `vfs` desde MyShell.
- `perm_test.txt` / `perm_out.txt` — denegaciones y ACL que habilita lectura a `bob` sobre un `0600`.
- `smoke_test.txt`, `edge_test.txt`, `persist_test.txt`, `integration_test.txt` y sus `*_out.txt` — humo, indirecto simple (7000 B), persistencia e integración.
- `vfs.disk` — disco virtual persistente (se regenera con `mkfs`).
- `auditoria_seguridad.txt` — bitácora completa de accesos permitidos y denegados (`mkfs` la reinicia).
