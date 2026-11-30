# VFS-URP -- Entregable 4 (Sistemas Operativos IF 0702, URP 2026-II)
CC      ?= gcc
CFLAGS  ?= -Wall -Wextra -Werror -O2 -std=c11

.PHONY: all clean demo test regresion evidencia integrate

all: vfs

vfs: vfs.c
	$(CC) $(CFLAGS) vfs.c -o vfs

# Demostracion directa (dentro del directorio Entregable4)
demo: vfs
	./vfs < demo_comandos.txt | tee demo_salida.txt

# Prueba rapida de humo
test: vfs
	./vfs < smoke_test.txt > smoke_out.txt

# Pruebas de regresion automaticas (seguridad, bitacora, disco lleno, persistencia)
regresion: vfs
	bash run_regresion.sh

# Regenera TODA la evidencia (el orden importa: persist_test usa el disco de la demo)
evidencia: vfs
	./vfs < smoke_test.txt   > smoke_out.txt
	./vfs < edge_test.txt    > edge_out.txt
	./vfs < perm_test.txt    > perm_out.txt
	./vfs < demo_comandos.txt > demo_salida.txt
	./vfs < persist_test.txt > persist_out.txt

# Compila el shell inicial con el comando 'vfs' integrado (se ejecuta desde ..)
integrate:
	$(MAKE) -C .. myshell

clean:
	rm -f vfs vfs.disk auditoria_seguridad.txt \
	      demo_salida.txt smoke_out.txt persist_out.txt edge_out.txt perm_out.txt
