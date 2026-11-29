# VFS-URP -- Entregable 4 (Sistemas Operativos IF 0702, URP 2026-II)
CC      ?= gcc
CFLAGS  ?= -Wall -Wextra -Werror -O2 -std=c11

.PHONY: all clean demo test integrate

all: vfs

vfs: vfs.c
	$(CC) $(CFLAGS) vfs.c -o vfs

# Demostracion directa (dentro del directorio Entregable4)
demo: vfs
	./vfs < demo_comandos.txt | tee demo_salida.txt

# Prueba rapida de humo
test: vfs
	./vfs < smoke_test.txt > smoke_out.txt

# Compila el shell inicial con el comando 'vfs' integrado (se ejecuta desde ..)
integrate:
	$(MAKE) -C .. myshell

clean:
	rm -f vfs vfs.disk auditoria_seguridad.txt \
	      demo_salida.txt smoke_out.txt persist_out.txt edge_out.txt
