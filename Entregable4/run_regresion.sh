#!/bin/bash
# Pruebas de regresion de VFS-URP (Entregable 4).
# Uso:  make regresion      (o)      bash run_regresion.sh
# Cada prueba arranca desde un disco nuevo (mkfs) en un directorio temporal.
cd "$(dirname "$0")"
BIN="$(pwd)/vfs"
[ -x "$BIN" ] || { echo "Compile primero: make"; exit 2; }
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
cd "$TMP"

PASS=0; FAIL=0
ok()   { echo "  [PASS] $1"; PASS=$((PASS+1)); }
bad()  { echo "  [FAIL] $1"; FAIL=$((FAIL+1)); }
has()  { grep -aqF -- "$2" <<<"$OUT" && ok "$1" || bad "$1  (falta: $2)"; }
hasnt(){ grep -aqF -- "$2" <<<"$OUT" && bad "$1  (aparece: $2)" || ok "$1"; }
run()  { OUT="$("$BIN" 2>&1)"; RC=$?; }   # lee comandos de stdin

echo "T1  invitado no puede chmod/setacl (antes: ALLOW sin sesion)"
run <<'EOF'
mkfs
chmod 777 /etc
setacl /etc bob rwx
login root root123
stat /etc
getacl /etc bob
exit
EOF
N=$(grep -ac "requiere sesion activa" <<<"$OUT")
[ "$N" -eq 2 ] && ok "chmod y setacl de invitado denegados por el monitor" || bad "denegaciones de invitado = $N (esperado 2)"
has   "/etc conserva modo 0755"        "modo drwxr-xr-x"
has   "/etc sin ACL"                   "(vacia)"

echo "T2  bob no atraviesa /home/ana (antes: leia notas.txt)"
run <<'EOF'
mkfs
login bob bob123
cat /home/ana/notas.txt
cd /home/ana
exit
EOF
hasnt "bob NO lee notas de ana"        "Hola, soy ana"
has   "monitor deniega ejecucion"      "quiere ejecucion sobre"

echo "T3  la bitacora no se detiene (antes: solo ~15 eventos)"
run < <(
  echo mkfs; echo "login ana ana123"
  for i in $(seq 1 90); do echo "cat /shared/confidencial.txt"; done
  echo logout; echo "login bob bob123"; echo "cat /etc/shadow"
  echo "journal"; echo exit
)
has   "journal conserva el evento mas reciente (bob)" "bob       |leer_archivo"
LINES=$(wc -l < auditoria_seguridad.txt)
[ "$LINES" -ge 92 ] && ok "auditoria_seguridad.txt registra todo ($LINES lineas)" \
                     || bad "auditoria_seguridad.txt incompleto ($LINES lineas)"
printf 'mount\njournal\nexit\n' | "$BIN" > j2.txt 2>&1
grep -aq "bob       |leer_archivo" j2.txt && ok "la bitacora persiste en disco tras remount" \
                                        || bad "bitacora no persistio"

echo "T4  disco lleno no se cae (antes: buffer overflow / abort)"
python3 - <<'PY'
big = "B" * 16000
cmds = ["mkfs", "login ana ana123"]
for i in range(12):
    cmds += [f"touch /shared/f{i}", f'write /shared/f{i} "{big}"']
cmds += ["df", "rm /shared/f0", "touch /shared/nuevo", 'write /shared/nuevo "cabe de nuevo"',
         "cat /shared/nuevo", "exit"]
open("full.txt", "w").write("\n".join(cmds) + "\n")
PY
OUT="$("$BIN" < full.txt 2>&1)"; RC=$?
[ "$RC" -eq 0 ] && ok "termina con codigo 0 (sin abort)" || bad "codigo de salida $RC"
has   "informa disco sin bloques libres" "sin bloques libres"
has   "tras liberar espacio vuelve a escribir" "cabe de nuevo"
hasnt "sin overflow"                   "overflow"

echo "T5  sticky bit en /shared"
run <<'EOF'
mkfs
login ana ana123
touch /shared/a.txt
ls -l /
logout
login bob bob123
rm /shared/a.txt
logout
login ana ana123
rm /shared/a.txt
exit
EOF
has   "/shared muestra 't'"            "drwxrwxrwt"
has   "bob no borra archivo ajeno"     "sticky bit"
has   "la duena si lo borra"           "Eliminado: /shared/a.txt"

echo "T6  ACL: concede y restringe"
run <<'EOF'
mkfs
login ana ana123
touch /shared/s.txt
write /shared/s.txt "dato"
chmod 600 /shared/s.txt
logout
login bob bob123
cat /shared/s.txt
logout
login ana ana123
setacl /shared/s.txt bob r
logout
login bob bob123
cat /shared/s.txt
write /shared/s.txt "x"
logout
login ana ana123
setacl /shared/s.txt bob ---
logout
login bob bob123
cat /shared/s.txt
exit
EOF
N=$(grep -ac "DENEGADO: bob quiere lectura" <<<"$OUT")
[ "$N" -eq 2 ] && ok "lectura denegada antes y despues de ACL '---'" || bad "denegaciones de lectura = $N (esperado 2)"
has   "ACL r permite leer"             "dato"
has   "ACL r no permite escribir"      "DENEGADO: bob quiere escritura"

echo "T7  no se filtra la existencia de archivos ajenos"
run <<'EOF'
mkfs
login bob bob123
touch /home/ana/notas.txt
exit
EOF
hasnt "no dice 'ya existe'"            "ya existe"
has   "dice DENEGADO"                  "DENEGADO"

echo "T8  chmod/setacl solo propietario o root"
run <<'EOF'
mkfs
login bob bob123
chmod 600 /shared/publico.txt
setacl /shared/publico.txt bob rwx
exit
EOF
N=$(grep -ac "solo el propietario o root" <<<"$OUT")
[ "$N" -eq 2 ] && ok "ambas operaciones denegadas a no propietario" || bad "denegaciones = $N (esperado 2)"

echo "T9  mensajes: invitado no ve 'no existe' enganoso"
run <<'EOF'
mkfs
cat /etc/shadow
exit
EOF
hasnt "sin 'no existe'"                "no existe"
has   "pide login"                     "requiere sesion activa"

echo "T10 nombre demasiado largo"
run <<'EOF'
mkfs
login ana ana123
touch /home/ana/este_nombre_es_demasiado_largo_para_el_fs
exit
EOF
has   "informa nombre largo"           "nombre demasiado largo"

echo "T11 persistencia entre procesos"
printf 'mkfs\nlogin ana ana123\nwrite /home/ana/p.txt "x"\ntouch /home/ana/p.txt\nwrite /home/ana/p.txt "persiste"\nexit\n' | "$BIN" >/dev/null 2>&1
OUT="$(printf 'mount\nlogin ana ana123\ncat /home/ana/p.txt\nexit\n' | "$BIN" 2>&1)"
has   "archivo sobrevive a un nuevo mount" "persiste"

echo "T12 ACL llena (max 4 entradas) lo informa"
run <<'EOF'
mkfs
login root root123
setacl /shared/publico.txt ana r
setacl /shared/publico.txt bob r
setacl /shared/publico.txt carla r
exit
EOF
has   "3 entradas aceptadas"           "carla = 004"

echo
echo "RESULTADO: $PASS pruebas OK, $FAIL fallidas"
[ "$FAIL" -eq 0 ]
