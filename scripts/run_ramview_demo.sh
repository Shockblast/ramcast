#!/usr/bin/env bash
# run_ramview_demo.sh - Demo de RAMView en un solo comando.
#
#   - Modo por defecto: CLI (consola).
#   - ro agente: ./run_ramview_demo.sh gui   ->  abre la GUI ImGui
#   - ./run_ramview_demo.sh cli --check     ->  cliente de consola + flags
#
# Arranca test_ramcast_client (app instrumentada), espera a que cree el
# socket, lanza el host RAMView y al terminar limpia los procesos.

set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" &>/dev/null && pwd)"
ROOT="$(cd "$SCRIPT_DIR/.." &>/dev/null && pwd)"

SOCK="${RAMVIEW_SOCK:-/tmp/ramcast_test.sock}"
BUILD=debug
MODE="${1:-cli}"
shift || true

echo "[ramview] building (BUILD=$BUILD)..."
make -C "$ROOT" debug_pc BUILD=$BUILD >/dev/null
make -C "$ROOT" test_client BUILD=$BUILD >/dev/null

CLIENT="$ROOT/bin/linux/test_ramcast_client"

echo "[ramview] starting instrumented app... ($SOCK)"
rm -f "$SOCK"
"$CLIENT" "$SOCK" > /tmp/ramview_client.log 2>&1 &
CLIENT_PID=$!

cleanup() {
	echo
	echo "[ramview] stopping app (pid $CLIENT_PID)..."
	kill -9 "$CLIENT_PID" 2>/dev/null || true
	rm -f "$SOCK"
}
trap cleanup EXIT

# Esperar a que el socket exista
for _ in $(seq 1 20); do
	[ -S "$SOCK" ] && break
	sleep 0.2
done
if [ ! -S "$SOCK" ]; then
	echo "[ramview] ERROR: app no creó el socket" >&2
	cat /tmp/ramview_client.log >&2
	cleanup
	exit 1
fi

case "$MODE" in
	gui|GUI)
		make -C "$ROOT" ramview_gui BUILD=$BUILD >/dev/null
		echo "[ramview] launching GUI... (ciérrala para salir)"
		"$ROOT/bin/linux/ramview_gui" "$SOCK" ;;
	cli|CLI|*)
		make -C "$ROOT" ramview_cli BUILD=$BUILD >/dev/null
		echo "[ramview] launching CLI... (args: $*)"
		"$ROOT/bin/linux/ramview_cli" "$SOCK" "$@" ;;
esac
exit 0