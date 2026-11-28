#!/usr/bin/env bash
# Publica o build actual por OTA.
#
# O OTA só leva a app (assets e partições continuam a exigir USB). Depois do
# primeiro OTA a placa arranca de ota_1, por isso `write-flash 0x100000` escreve
# uma partição que nunca é executada — este script é o caminho normal.
#
# Uso:
#   scripts/publish_ota.sh                  # usa build-wake/xiaozhi.bin
#   scripts/publish_ota.sh outro/build.bin
#
# A versão vem do PROJECT_VER em CMakeLists.txt: subir antes de compilar.
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BIN="${1:-$REPO_ROOT/build-wake/xiaozhi.bin}"
SERVER_DIR="${SERVER_DIR:-$HOME/projects/xiaozhi-esp32-server/main/xiaozhi-server}"
MODEL="xh-s3e-ai"

VER="$(sed -n 's/^set(PROJECT_VER "\(.*\)")/\1/p' "$REPO_ROOT/CMakeLists.txt" | head -1)"
[[ -n "$VER" ]] || { echo "erro: PROJECT_VER não encontrado em CMakeLists.txt" >&2; exit 1; }
[[ -f "$BIN" ]] || { echo "erro: $BIN não existe — compila primeiro" >&2; exit 1; }
[[ -d "$SERVER_DIR/data/bin" ]] || { echo "erro: $SERVER_DIR/data/bin não existe" >&2; exit 1; }

DEST="$SERVER_DIR/data/bin/${MODEL}_${VER}.bin"
cp "$BIN" "$DEST"
echo "publicado: $DEST ($(stat -c %s "$DEST") bytes)"

# Fica a versão actual + a anterior mais recente (rede de rollback).
cd "$SERVER_DIR/data/bin"
ls -1t "${MODEL}"_*.bin 2>/dev/null | tail -n +3 | xargs -r rm -f
echo "versões em data/bin:"
ls -1 "${MODEL}"_*.bin

systemctl --user restart hermes-voice-node
echo "servidor reiniciado — a placa apanha a ${VER} ao reiniciar"
