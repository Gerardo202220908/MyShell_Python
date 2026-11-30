#!/bin/bash
# Entregable 4 -- demostracion integrada: se ejecuta DENTRO de myshell
# Uso desde ~/MyShell_Python:
#   ./myshell
#   myshell$ vfs
#   vfs$ mkfs
#   vfs$ ... (comandos de esta demo; la secuencia exacta esta en demo_comandos.txt)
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
  7. ls -l /                    -> jerarquia (note /shared con sticky bit: t)
  8. cd /home/ana
  9. pwd
 10. ls -l
 11. stat notas.txt             -> inodo, timestamps, punteros directos
 12. cat notas.txt

Parte 3 - Control de acceso (ACL)
 13. cat /etc/shadow            -> DENEGADO: archivo de root modo 0600
 14. cat /shared/confidencial.txt -> DENEGADO: sin permiso UNIX ni ACL
 15. logout
 16. login root root123
 17. setacl /shared/confidencial.txt ana r   -> ACL explicita a ana
 18. getacl /shared/confidencial.txt ana
 19. logout
 20. login ana ana123
 21. cat /shared/confidencial.txt -> PERMITIDO por ACL (no por modo UNIX)

Parte 3b - Aislamiento entre usuarios
 22. touch /shared/ana.txt
 23. logout
 24. login bob bob123
 25. cat /home/ana/notas.txt    -> DENEGADO: sin permiso x en /home/ana
 26. chmod 777 /home/ana/notas.txt -> DENEGADO: solo propietario o root
 27. rm /shared/ana.txt         -> DENEGADO: sticky bit en /shared
 28. logout
 29. login ana ana123
 30. rm /shared/ana.txt         -> PERMITIDO: es la duena

Parte 4 - Operaciones de directorios y enlaces (rubrica: 4 pts)
 31. mkdir /home/ana/proyecto
 32. touch /home/ana/proyecto/apunte.txt
 33. write /home/ana/proyecto/apunte.txt "Tema 4: sistemas de archivos"
 34. append /home/ana/proyecto/apunte.txt " y control de acceso"
 35. cat /home/ana/proyecto/apunte.txt
 36. ln /home/ana/proyecto/apunte.txt /home/ana/proyecto/enlace.txt
 37. stat /home/ana/proyecto/enlace.txt   -> mismo inodo, nlink=2
 38. chmod 600 /home/ana/proyecto/apunte.txt
 39. rmdir /home/ana/proyecto             -> DENEGADO: no esta vacio
 40. rm /home/ana/proyecto/enlace.txt
 41. rm /home/ana/proyecto/apunte.txt
 42. rmdir /home/ana/proyecto
 43. ls -l /home/ana

Parte 5 - Persistencia y auditoria
 44. inodes                     -> tabla de inodos despues de las operaciones
 45. logout
 46. chmod 777 /etc             -> DENEGADO: requiere sesion activa
 47. cat /etc/shadow            -> DENEGADO: requiere sesion activa
 48. journal                    -> bitacora con ALLOW/DENY del monitor
 49. sync
 50. unmount
 51. exit                       -> vuelve a MyShell
COMANDOS
