#!/bin/zsh
# ダブルクリックでゲームを始める
cd "$(dirname "$0")"
if [[ ! -f Binaries/Mac/libUnrealEditor-CitySmash.dylib ]]; then
	echo "はじめに1回だけ準備します（1分ほど）"
	Tools/build.sh || { echo "準備に失敗しました"; exit 1; }
fi
echo "起動しています。10秒ほどで画面が出ます"
exec "/Users/Shared/Epic Games/UE_5.9/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$PWD/CitySmash.uproject" \
	-game -windowed -ResX=1600 -ResY=1000 -nosplash -nosound -log=CitySmash.log "$@" > /dev/null 2>&1
