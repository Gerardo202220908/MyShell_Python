#!/bin/bash
# Entregable 4 -- demostracion integrada: se ejecuta DENTRO de myshell
# Uso desde ~/MyShell_Python:
#   ./myshell
#   myshell$ vfs
#   vfs$ mkfs
#   vfs$ ... (comandos de esta demo)
#
# Tambien puede ejecutarse directamente:  ./Entregable4/demo_e4.sh
set -eu
cd "$(dirname "$0")"

cat <<'COMANDOS'
===============================================================================
 DEMOSTRACION VFS-URP -- SISTEMA DE ARCHIVOS SIMULADO (ENTREGABLE 4)
===============================================================================
Parte 1 - Estructura del disco virtual y formateo
  1. mkfs                       -> crea vfs.disk (128 KB, 256 bloques, 64 inodos)
  2. mount                      -> monta el contenedor en /
  3. super                      -> muestra el superbloque
  4. df                         -> muestra bloques/inodos libres
  5. bitmap                     -> transparencia del mapa de bits

Parte 2 - Navegacion, metadatos y lectura
  6. login ana ana123           -> autenticacion con hash salt+password
  7. ls -l /                    -> jerarquia de directorios
  8. cd /home/ana
  9. pwd
 10. ls -l
 11. stat notas.txt             -> inodo, timestamps, punteros directos
 12. cat notas.txt

Parte 3 - Control de acceso
 13. cat /etc/shadow            -> DENEGADO: archivo de root modo 0600
 14. cat /shared/confidencial.txt -> DENEGADO: sin permiso UNIX ni ACL
 15. logout
 16. login root root123
 17. setacl /shared/confidencial.txt ana r   -> ACL explicita a ana
 18. getacl /shared/confidencial.txt ana
 19. logout
 20. login ana ana123
 21. cat /shared/confidencial.txt -> PERMITIDO por ACL (no por modo UNIX)

Parte 4 - Operaciones de directorios y enlaces (rubrica: 4 pts)
 22. mkdir /home/ana/proyecto
 23. touch /home/ana/proyecto/apunte.txt
 24. write /home/ana/proyecto/apunte.txt "Tema 4: sistemas de archivos"
 25. append /home/ana/proyecto/apunte.txt "y control de acceso"
 26. cat /home/ana/proyecto/apunte.txt
 27. ln /home/ana/proyecto/apunte.txt /home/ana/proyecto/enlace.txt
 28. stat /home/ana/proyecto/enlace.txt   -> mismo inodo, nlink=2
 29. chmod 600 /home/ana/proyecto/apunte.txt
 30. rmdir /home/ana/proyecto             -> DENEGADO: no esta vacio
 31. rm /home/ana/proyecto/enlace.txt
 32. rm /home/ana/proyecto/apunte.txt
 33. rmdir /home/ana/proyecto
 34. ls -l /home/ana

Parte 5 - Persistencia y auditoria
 35. inodes                     -> tabla de inodos despues de las operaciones
 36. journal                    -> bitacora con ALLOW/DENY del monitor
 37. cat /etc/shadow            -> DENEGADO tras cerrar sesion (sin credenciales)
 38. sync
 39. unmount
 40. exit                       -> vuelve a MyShell
COMANDOS
