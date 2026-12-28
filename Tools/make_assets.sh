#!/bin/bash
# Contentの素材を作り直す（素材を作るPythonを直したときだけ使う。約10秒。Tools/build.sh と同時に動かすと失敗する）
# 使い方: Tools/make_assets.sh [M_Building|M_BuildingCut|M_Dust|M_Paint|M_Beam|M_Pillar|M_Glow|M_Tank]（名前を省くと全部）
ONLY="$1"
cd "$(dirname "$0")/.." || exit 1
ENGINE="/Users/Shared/Epic Games/UE_5.9/Engine/Binaries/Mac/UnrealEditor-Cmd"
KEEP="$(mktemp -d)"
make() { # 名前 スクリプト
	[ -n "$ONLY" ] && [ "$ONLY" != "$1" ] && return 0
	mv "Content/$1.uasset" "$KEEP/" 2>/dev/null
	ASSET="$1" "$ENGINE" "$PWD/CitySmash.uproject" -run=pythonscript "-script=$PWD/Tools/$2" -unattended -nosplash -AllowCommandletRendering -stdout > "$KEEP/$1.log" 2>&1
	grep -E "LogPython: Error|SM6.*rror|Failed to compile|err0:" "$KEEP/$1.log" | cut -c30-260 | head -15
	if [ -f "Content/$1.uasset" ]; then echo "$1 OK"; else echo "$1 失敗。元に戻します"; mv "$KEEP/$1.uasset" Content/ 2>/dev/null; return 1; fi
}
make M_Building make_material.py & A=$!
make M_Dust make_dust.py & B=$!
make M_Paint make_paint.py & C=$!
make M_Beam make_beam.py & D=$!
make M_Pillar make_beam.py & E=$!
make M_Glow make_glow.py & F=$!
make M_BuildingCut make_material.py & G=$!
make M_Tank make_tank.py & H=$!
wait $A; RA=$?; wait $B; RB=$?; wait $C; RC=$?; wait $D; RD=$?; wait $E; RE=$?; wait $F; RF=$?; wait $G; RG=$?; wait $H; RH=$?
exit $((RA + RB + RC + RD + RE + RF + RG + RH))
