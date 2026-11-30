# Correcciones aplicadas a vfs.c (revisión del Entregable 4)

| # | Problema | Evidencia previa | Corrección | Prueba |
|---|---|---|---|---|
| 1 | No se exigía `x` sobre el directorio que contiene el último componente: bob leía `/home/ana/notas.txt` (dir `0700`) | `edge_out.txt` | `resolve_path` comprueba `x` en cada directorio recorrido | T2 |
| 2 | Un invitado podía `chmod`/`setacl` (rutas de un componente); un no propietario con permiso `w` pasaba el monitor y la orden se ignoraba registrando ALLOW | prueba manual: `chmod 777 /etc` sin login → ALLOW | `owner_or_root()`: solo propietario o root, nunca invitado, y siempre audita | T1, T8 |
| 3 | La bitácora dejaba de registrar tras ~15 eventos (y también el archivo de auditoría, que quedaba mezclado entre corridas) | `demo_salida.txt` paso 36 truncado; `persist_out.txt` 885 chars | `audit()` escribe siempre al archivo; el diario es circular y ocupa 8 bloques; `mkfs` reinicia el log | T3 |
| 4 | Disco lleno: `(uint16_t)alloc_block()` convertía -1 en 65535 → desbordamiento y `abort` | prueba con archivos de 16000 B → exit 134 | `alloc_block_u16()`; `file_write` verifica espacio antes de modificar (sin truncados a medias) | T4 |
| 5 | Cualquiera borraba archivos ajenos en `/shared` | bob borró `ana.txt` | sticky bit (`1777`, se ve `drwxrwxrwt`) | T5 |
| 6 | `touch`/`mkdir`/`ln`/`rm` revelaban existencia antes de comprobar permisos | `ya existe` en dir ajeno | el monitor se evalúa primero | T7 |
| 7 | ACL: el usuario con entrada perdía los bits de "otros" y no podía restringirse | `effective_rights` | orden propietario → ACL → grupo → otros; `setacl ... ---` deniega; ACL llena se informa | T6, T12 |
| 8 | Mensaje "no existe" enganoso cuando la causa era una denegación | `perm_out.txt` | `path_denied` | T9 |
| 9 | `/etc/passwd` con nombres `anapass...` y `/etc/shadow` sin bob ni carla | `inodes`/`cat` | se generan desde la tabla `USERS` | — |
| 10 | "diario" que no era diario | superbloque `diario=limpio` | renombrado a bitácora; se muestra su tamaño | — |
| 11 | `ln` incrementaba nlink aunque `dir_add` fallara; nombres >23 chars se truncaban en silencio; `unmount` no cerraba sesión | revisión de código | comprobados / error explícito / sesión reiniciada | T10 |
| 12 | Archivos con finales de línea CRLF | `file vfs.c` | convertidos a LF | — |

Geometría nueva: bitácora en bloques 12–19, datos en 20–255 (236 bloques).
Actualiza el informe y la presentación: mapa de disco, capturas de `demo_salida.txt`,
`superbloque` (`datos@20 (236)`, `bitacora=… B`) y la tabla de la rúbrica.
