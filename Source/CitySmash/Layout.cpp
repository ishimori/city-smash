#include "Layout.h"
#include "City.h"

namespace
{
	constexpr int32 Rows = City::Rows, Cols = City::Cols, Lots = Rows * Cols;
	float Hill(float U, float V, float X, float Y, float W) { return FMath::Exp(-(FMath::Square(U - X) + FMath::Square((V - Y) * 0.8f)) / (W * W)); }

	/** 街の性格。使うビルの型と壁の色をまるごと変えて、ひと目でちがう街にする */
	struct FTheme
	{
		const TCHAR* Name;
		TArray<int32> Tall, Low;             // 高い所と低い所に使う型（番号は ASmashPawn::MakeTypes の並び）。隣り合わせを避けるため3つ以上
		TArray<int32> TallColor, LowColor;   // 壁の色（make_material.py の番号）
	};
	const FTheme Theme[FLayout::Themes] = {
		{ TEXT("赤れんがの下町と巨塔"), { 14, 14, 14 }, { 12, 6, 2, 13 }, { 8 }, { 6, 7, 16, 6 } },
		{ TEXT("ガラスの摩天楼"), { 1, 9, 11 }, { 11, 9, 1 }, { 11, 11, 18, 4 }, { 11, 4 } },
		{ TEXT("白い港町"), { 3, 10, 7 }, { 6, 13, 12, 10 }, { 8 }, { 8, 8, 13 } },
		{ TEXT("大きな公園の街"), { 0, 8, 4, 14 }, { 6, 12, 10 }, { 9, 0, 1 }, { 16, 8 } },
		{ TEXT("色とりどりの運河の街"), { 3, 2, 10 }, { 13, 6, 10, 12, 2 }, { 12, 13, 14, 15 }, { 12, 13, 14, 15, 16, 8 } },
		{ TEXT("海辺にそびえる壁"), { 14, 1, 9, 8 }, { 6, 12, 13 }, { 8, 13, 11 }, { 16, 9 } },
		{ TEXT("黒い摩天楼"), { 14, 8, 9, 1, 0 }, { 4, 9, 7 }, { 10, 10, 18 }, { 10, 18 } },
		{ TEXT("金色の尖塔の街"), { 5, 8, 0 }, { 5, 3, 10 }, { 14, 9, 17 }, { 14, 9 } } };

	bool Clash(const TArray<int32>& T, int32 i, int32 Type)
	{
		const int32 C = i % Cols, R = i / Cols;
		return Type >= 0 && ((C > 0 && T[i - 1] == Type) || (C < Cols - 1 && T[i + 1] == Type) || (R > 0 && T[i - Cols] == Type) || (R < Rows - 1 && T[i + Cols] == Type));
	}

	FLayout Old()
	{
		FLayout L; L.Name = TEXT("はじめの街"); L.Type.SetNum(Lots); L.Shade.Init(0, Lots);
		FRandomStream Lay(5);
		for (int32 i = 0; i < Lots; ++i)
		{
			static const int32 A[] = { 0, 1, 5, 4 }, B[] = { 3, 4, 7, 2 }, D[] = { 2, 6, 3, 6 };
			const int32 C = i % Cols, R = i / Cols;
			const float High = 1.15f - FMath::Abs(C - (Cols - 1) * 0.5f) / Cols * 1.3f - (R == 0 ? 0.6f : R == 1 ? 0.25f : 0) + Lay.FRandRange(-0.35f, 0.35f);
			for (int32 Try = 0; Try < 8; ++Try)
			{
				const int32 k = Lay.RandHelper(4);
				L.Type[i] = High > 0.75f ? A[k] : High > 0.4f ? B[k] : D[k];
				if ((C == 0 || L.Type[i - 1] != L.Type[i]) && (R == 0 || L.Type[i - Cols] != L.Type[i])) { break; }
			}
		}
		return L;
	}
}

FLayout FLayout::Make(int32 No)
{
	if (No <= 0) { return Old(); }
	const int32 K = No % Themes;
	const FTheme& Of = Theme[K];
	FRandomStream Lay(No * 7919 + 13);
	for (int32 k = 0; k < 4; ++k) { Lay.FRand(); }
	FLayout L; L.Name = Of.Name;
	const bool bFlip = Lay.FRand() < 0.5f; // 左右を入れ替える
	L.Type.Init(0, Lots); L.Shade.Init(0, Lots);
	auto At = [&](int32 R, int32 C) -> int32& { return L.Type[R * Cols + C]; };

	// 高い所（0〜1の高さで、0.5より上が高いビル）
	const float X = Lay.FRandRange(0.25f, 0.75f), Y = Lay.FRandRange(0.35f, 0.7f);
	const int32 Wall = Lay.RandRange(2, 3);
	int32 ParkTop = Rows;
	auto Shape = [&](float U, float V, int32 R) -> float
	{
		switch (K)
		{
		case 0: return 0;                                                       // 巨塔は下で1本だけ置く
		case 1: return 0.9f;
		case 2: return V * 0.75f;                                               // 丘へ向かって少しずつ高く
		case 3: return R > ParkTop ? 0.f : 0.75f;                               // 眺め始める側は低くして、公園を見せる
		case 4: return 0.35f;
		case 5: return R < Wall ? 1.f : 0.f;
		case 6: return 0.45f + 0.6f * FMath::Max(Hill(U, V, X, Y, 0.34f), Hill(U, V, 1 - X, 1.05f - Y, 0.24f)); // 高い所が2つ
		default: return 0.3f + 0.6f * FMath::Max(Hill(U, V, X, Y, 0.35f), Hill(U, V, 1 - X, 1 - Y, 0.25f));
		}
	};

	// 公園と運河
	if (K == 3) { const int32 C0 = Lay.RandRange(5, 7), R0 = Lay.RandRange(4, 6); ParkTop = R0 + 7; for (int32 R = R0; R < R0 + 8; ++R) for (int32 C = C0; C < C0 + 12; ++C) { At(R, C) = Park; } }
	else if (K == 4) { const int32 R0 = Lay.RandRange(1, 2); for (int32 R = R0; R < R0 + 12; R += 3) for (int32 C = 0; C < Cols; ++C) { At(R, C) = Water; } }
	else { for (int32 k = Lay.RandRange(3, 7); k > 0; --k) { At(Lay.RandRange(0, Rows - 2), Lay.RandRange(0, Cols - 1)) = Park; } } // 見始める一番上の列には作らない
	TArray<int32> Lone; // 巨塔。離して4本
	if (K == 0) { for (int32 k = 0; k < 4; ++k) { Lone.Add(((k / 2 ? 9 : 2) + Lay.RandRange(0, 3)) * Cols + (k % 2 ? 15 : 3) + Lay.RandRange(0, 5)); } }

	for (int32 i = 0; i < Lots; ++i)
	{
		const int32 R = i / Cols, C = i % Cols;
		if (Lone.Contains(i)) { L.Type[i] = 14; L.Shade[i] = 8; continue; }
		if (L.Type[i] < 0) { continue; }
		const float U = (float)C / (Cols - 1), V = (float)R / (Rows - 1);
		const bool bTall = Shape(bFlip ? 1 - U : U, V, R) + Lay.FRandRange(-0.2f, 0.2f) > 0.5f;
		const TArray<int32>& Kinds = bTall ? Of.Tall : Of.Low;
		const TArray<int32>& Colors = bTall ? Of.TallColor : Of.LowColor;
		const int32 First = Lay.RandHelper(840);
		for (int32 k = 0; k < Kinds.Num(); ++k)
		{
			L.Type[i] = Kinds[(First + k) % Kinds.Num()];
			if (!(C && At(R, C - 1) == L.Type[i]) && !(R && At(R - 1, C) == L.Type[i])) { break; }
		}
		L.Shade[i] = Colors[Lay.RandHelper(Colors.Num())];
	}

	// 目玉の建物は4つ。手前（坂の上の側）は公園か低い建物にして、隠れないようにする。Deep=何列先まで低くするか
	auto Place = [&](int32 Mark, int32 R, int32 C, int32 Deep)
	{
		const int32 Wide = IsWide(Mark) ? 2 : 1;
		auto Free = [&](int32 r, int32 c) { const int32 T = At(r, c); return T != Water && T != Taken && T < FirstMark && !Lone.Contains(r * Cols + c); };
		while (R > 1 && !(Free(R, C) && Free(R, C + Wide - 1))) { --R; }
		for (int32 a = 0; a < Wide; ++a) { At(R, C + a) = a ? Taken : Mark; L.Shade[R * Cols + C + a] = 0; }
		for (int32 r = R + 1; r <= FMath::Min(Rows - 1, R + Deep); ++r) for (int32 c = C; c <= FMath::Min(Cols - 1, C + Wide); ++c)
		{
			const int32 i = r * Cols + c;
			if (!Free(r, c) || (K == 3 && L.Type[i] == Park)) { continue; }
			if (r == R + 1 && c < C + Wide) { L.Type[i] = Park; continue; }
			static const int32 Small[] = { 6, 12, 13 };
			for (int32 k = 0; k < 3; ++k) { L.Type[i] = Small[(k + r + c) % 3]; if (!Clash(L.Type, i, L.Type[i])) { break; } }
			L.Shade[i] = Of.LowColor[Lay.RandHelper(Of.LowColor.Num())];
		}
	};
	// その街の目玉は、見始める画面の真ん中あたりに
	const int32 Mark = FirstMark + K;
	if (K == 3) { Place(Mark, ParkTop - 1, 12, 0); } // 手前の右どなりまで公園の所
	else { Place(Mark, K == 5 ? 10 : 11, IsWide(Mark) ? 12 : Lay.RandRange(12, 13), Rows); }
	// ほかの3つは、左・右・海の側に散らす。どれが来るかは街ごとにちがう
	TArray<int32> More; for (int32 k = 0; k < Themes; ++k) { if (k != K) { More.Add(k); } }
	const int32 Spot[3][2] = { { K == 3 ? 12 : 8, 2 }, { K == 3 ? 12 : 8, 19 }, { K == 3 ? 2 : 4, 10 } };
	for (const int32* P : Spot) { const int32 k = Lay.RandHelper(More.Num()); Place(FirstMark + More[k], P[0] + Lay.RandRange(-1, 1), P[1] + Lay.RandRange(0, 2), 2); More.RemoveAt(k); }
	return L;
}

void FLayout::Check(int32 Num, const TArray<double>& Tons)
{
	double Min = 1e18, Max = 0; int32 Touching = 0, Few = Lots; TSet<uint32> Seen;
	for (int32 n = 1; n <= Num; ++n)
	{
		const FLayout L = Make(n);
		const double T = L.Total(Tons);
		Min = FMath::Min(Min, T); Max = FMath::Max(Max, T);
		int32 Built = 0;
		for (int32 i = 0; i < Lots; ++i) { Touching += Clash(L.Type, i, L.Type[i]); Built += L.Type[i] >= 0; }
		Few = FMath::Min(Few, Built);
		Seen.Add(GetArrayHash(L.Type.GetData(), L.Type.Num()));
		if (n <= Themes) { UE_LOGF(LogTemp, Display, "SMASH city %d %ls tons=%.0f buildings=%d", n, L.Name, T, Built); }
	}
	UE_LOGF(LogTemp, Display, "SMASH citycheck num=%d different=%d tons=%.0f..%.0f touching=%d fewest=%d", Num, Seen.Num(), Min, Max, Touching, Few);
}
