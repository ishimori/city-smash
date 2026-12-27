#pragma once
#include "CoreMinimal.h"

/** 1回分の街の並び。同じ番号からは、いつも同じ街ができる。番号0は、毎回変えるようにする前の街（重さの記録を比べるため） */
struct FLayout
{
	static constexpr int32 Park = -1, Themes = 8;
	TArray<int32> Type;   // 敷地ごとのビルの型（Park なら公園）
	TArray<int32> Shade;  // 敷地ごとの壁の色合い（0〜5。素材の make_material.py と対応）
	const TCHAR* Name = TEXT("");

	/** Tons=型ごとの重さ（トン）。どの街も全体の重さがほぼ同じになるように、高さをそろえる */
	static FLayout Make(int32 No, const TArray<double>& Tons);
	double Total(const TArray<double>& Tons) const { double T = 0; for (int32 t : Type) { T += t == Park ? 0 : Tons[t]; } return T; }
	/** 確認用：番号1からNum個の街を計算し、重さのずれと、同じ型が隣り合う数をログに出す */
	static void Check(int32 Num, const TArray<double>& Tons);
};
