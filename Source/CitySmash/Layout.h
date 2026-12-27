#pragma once
#include "CoreMinimal.h"

/** 1回分の街の並び。同じ番号からは、いつも同じ街ができる。番号0は、毎回変えるようにする前の街（重さの記録を比べるため） */
struct FLayout
{
	static constexpr int32 Park = -1, Water = -2, Taken = -3, Themes = 8; // Taken=となりの目玉の建物が使っている敷地
	static constexpr int32 FirstMark = 15; // 目玉の建物の型は、この番号から街の種類の順に並ぶ（ASmashPawn::MakeTypes）
	/** 目玉の建物が、右どなりの敷地も使うか */
	static bool IsWide(int32 T) { return T == FirstMark + 3 || T == FirstMark + 4 || T == FirstMark + 7; }
	TArray<int32> Type;   // 敷地ごとのビルの型（Park なら公園、Water なら運河）
	TArray<int32> Shade;  // 敷地ごとの壁の色（0〜18。素材の make_material.py と対応）
	const TCHAR* Name = TEXT("");

	/** 街の重さは街ごとに大きくちがう。点数のほうを、全部崩せば同じになるようにそろえる（FScoreBoard::Perfect） */
	static FLayout Make(int32 No);
	/** 街の番号から決まる時間帯。0=昼 1=夕暮れ 2=夜 */
	static constexpr int32 Hours = 3;
	static int32 Hour(int32 No) { return No <= 0 ? 0 : No / Themes % Hours; }
	double Total(const TArray<double>& Tons) const { double T = 0; for (int32 t : Type) { T += t < 0 ? 0 : Tons[t]; } return T; }
	/** 確認用：番号1からNum個の街を計算し、重さの幅と、同じ型が隣り合う数をログに出す */
	static void Check(int32 Num, const TArray<double>& Tons);
};
