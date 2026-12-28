#pragma once
#include "CoreMinimal.h"

/** 街の地形（坂・海）と、軽い崩れ方で積もった瓦礫の高さ。どこからでも引ける。 */
namespace City
{
	constexpr int32 Rows = 16, Cols = 24;
	constexpr double RowGap = 3800, Flat = 1400, Step = 230; // 段の間隔、平らな所の半分の幅、1段の高さ
	constexpr double Quay = -(Rows - 1) * 0.5 * RowGap - 2300, SeaZ = -300, SeaBed = -2500; // これより手前（y-）は海

	constexpr double Wide = Cols * 1750 + 2500; // 街の左右の端
	inline double RowY(int32 Row) { return (Row - (Rows - 1) * 0.5) * RowGap; }
	/** 地面の高さ（海では海底） */
	inline double Ground(double Y)
	{
		if (Y < Quay) { return SeaBed; }
		const double T = FMath::Clamp((Y - RowY(0)) / RowGap, 0.0, Rows - 1.0);
		const int32 R = FMath::FloorToInt32(T);
		return (R + FMath::Clamp(((T - R) * RowGap - Flat) / (RowGap - 2 * Flat), 0.0, 1.0)) * Step;
	}
	/** 目に見える面の高さ（海では水面） */
	inline double Surface(double Y) { return FMath::Max(Ground(Y), SeaZ); }

	void ClearRubble();
	double Rubble(double X, double Y);
	/** 破片を1つ積む。高い所からは低いほうへ転がる。Pは止まる場所に書き換わる */
	void Land(FVector& P, double Volume);
}
