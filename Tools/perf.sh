#!/bin/bash
# 重さと酔いの確認（約35秒）。12発を自動で撃ち、doc/L1/requirements.md の上限と比べる。
# 使い方: Tools/perf.sh [乱数の番号] [ゲームに渡す引数…]   ほかのゲームや重い作業を止めて、単独で実行する
cd "$(dirname "$0")/.." || exit 1
OUT="$(mktemp -d)"
shot() { printf "%s,CurX,%s;%s,CurY,%s;%s,LeftMouseButton,1;%s,LeftMouseButton,0;" "$1" "$2" "$1" "$3" "$(echo "$1+0.1"|bc)" "$(echo "$1+0.2"|bc)"; }
K="$(shot 1.5 0.5 0.46)$(shot 2 0.5 0.46)$(shot 3 0.25 0.46)$(shot 3.4 0.25 0.46)$(shot 4.4 0.75 0.46)$(shot 4.8 0.75 0.46)$(shot 6 0.35 0.42)$(shot 6.4 0.35 0.42)$(shot 8 0.6 0.42)$(shot 8.4 0.6 0.42)$(shot 14 0.3 0.4)$(shot 14.4 0.3 0.4)"
./遊ぶ.command "-Seed=${1:-4}" "-ShotDir=$OUT" -Shots=21 "-Keys=$K" "${@:2}" > /dev/null 2>&1 & P=$!
( sleep 60; kill $P 2>/dev/null ) > /dev/null 2>&1 & W=$!
{ wait $P; CODE=$?; } 2>/dev/null; disown $W; pkill -P $W 2>/dev/null; kill $W 2>/dev/null
CHAIN=$(grep -c "SMASH chain" ~/Library/Logs/CitySmash/CitySmash.log)
FIRED=$(grep -c "SMASH fire" ~/Library/Logs/CitySmash/CitySmash.log); echo "発射 $FIRED発（台本は12発）、止めた本物のクリック $(grep -c "SMASH real click" ~/Library/Logs/CitySmash/CitySmash.log)回"
DOWN=$(grep -oE "SMASH t=21.0 touched=[0-9]+" ~/Library/Logs/CitySmash/CitySmash.log | grep -oE "[0-9]+$")
# 起動直後と、撮影で止まる最後は除く
grep "SMASH sec" ~/Library/Logs/CitySmash/CitySmash.log | sed 's/.*SMASH sec *//' | awk -v code=$CODE -v chain=$CHAIN -v down=${DOWN:-0} -v fired=$FIRED '
{ s=$1; split($2,a,"="); for(i=3;i<=NF;i++){ split($i,b,"="); if(b[1]=="turn"&&s>1&&b[2]>t)t=b[2]; if(b[1]=="moving")m=b[2] }
  if(s>1&&s<21){ n++; if(a[2]>w){w=a[2];ws=s;wm=m} if(s<=3&&a[2]>i0)i0=a[2] } }
END { printf "終了コード %d、測れた秒数 %d、崩れたビル %d棟（10棟より少ないと測定は無効）、うち巻き込み %d棟\n撃つ前後（2〜3秒目）: %.1fミリ秒（上限16）\n一番重い1秒: %.1fミリ秒（%d秒目、動く破片%d、上限25）\n視点の勝手な回転: %.1f度（上限0）\n", code,n,down,chain,i0,w,ws,wm,t; exit !(code==0&&n>15&&fired==12&&down>=10&&w<=25&&i0<=16&&t==0) }' && echo "OK" || echo "上限を超えたか、測れていない"
