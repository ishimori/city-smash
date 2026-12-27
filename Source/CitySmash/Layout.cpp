#include "Layout.h"
#include "City.h"

namespace
{
	constexpr int32 Rows = City::Rows, Cols = City::Cols, Lots = Rows * Cols;
	constexpr double Goal = 776457; // 番号0の街の重さ（トン）
	// 高さの段階ごとに使う型（番号は ASmashPawn::MakeTypes の並び）
	const TArray<int32> Peak = { 14, 8, 1, 14, 4 }, Tall = { 0, 1, 5, 4, 8, 9 }, Mid = { 3, 7, 11, 2, 10, 9 }, Low = { 6, 12, 13, 10 };
	const TArray<int32>& Kinds(float High) { return High > 1.05f ? Peak : High > 0.75f ? Tall : High > 0.42f ? Mid : Low; }

	float Hill(float U, float V, float X, float Y, float W) { return FMath::Exp(-(FMath::Square(U - X) + FMath::Square((V - Y) * 0.8f)) / (W * W)); }

	/** 街の性格ごとの、高い所の分布。U=左から右、V=海から山（どちらも0〜1） */
	float Shape(int32 Theme, float U, float V, const FVector2f& At)
	{
		switch (Theme)
		{
		case 0: return 0.1f + 1.4f * Hill(U, V, 0.5f, 0.6f, 0.38f);                                       // 真ん中
		case 1: return 1.5f - 1.8f * V;                                                                  // 海沿い
		case 2: return -0.3f + 1.8f * V;                                                                  // 丘の上
		case 3: return 0.05f + 1.5f * FMath::Max(Hill(U, V, 0.15f, 0.3f, 0.26f), Hill(U, V, 0.82f, 0.75f, 0.28f)); // 二つの山
		case 4: return -0.3f + 1.8f * U;                                                                  // 片側
		case 5: return 0.1f + 1.5f * FMath::Exp(-FMath::Square((U - 0.5f) / 0.17f));                       // 大通りの両側
		case 6: return 0.1f + 1.9f * Hill(U, V, At.X, At.Y, 0.30f);                                       // 一角だけ
		default: return 1.5f - 2.2f * FMath::Abs(FMath::Sqrt(FMath::Square((U - 0.5f) * 1.5f) + FMath::Square(V - 0.57f)) - 0.32f); // 公園のまわり
		}
	}

	bool Clash(const TArray<int32>& T, int32 i, int32 Type)
	{
		const int32 C = i % Cols, R = i / Cols;
		return Type != FLayout::Park && ((C > 0 && T[i - 1] == Type) || (C < Cols - 1 && T[i + 1] == Type) || (R > 0 && T[i - Cols] == Type) || (R < Rows - 1 && T[i + Cols] == Type));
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

FLayout FLayout::Make(int32 No, const TArray<double>& Tons)
{
	if (No <= 0) { return Old(); }
	static const TCHAR* Names[Themes] = { TEXT("まんなかの摩天楼"), TEXT("海沿いの摩天楼"), TEXT("丘の上の摩天楼"), TEXT("ふたつの摩天楼街"), TEXT("片側だけの摩天楼"), TEXT("大通りの谷間"), TEXT("下町にそびえる一角"), TEXT("公園をかこむ街") };
	const int32 Theme = No % Themes;
	FRandomStream Lay(No * 7919 + 13);
	for (int32 k = 0; k < 4; ++k) { Lay.FRand(); }
	FLayout L; L.Name = Names[Theme];
	L.Shade.SetNum(Lots);
	const bool bFlip = Lay.FRand() < 0.5f;
	const FVector2f At(Lay.FRandRange(0.2f, 0.8f), Lay.FRandRange(0.25f, 0.8f));

	// 公園
	TArray<bool> Green; Green.Init(false, Lots);
	if (Theme == 7) { for (int32 R = 3; R < 6; ++R) for (int32 C = 5; C < 7; ++C) { Green[R * Cols + C] = true; } }
	else
	{
		const int32 Num = Lay.RandRange(1, 3);
		for (int32 k = 0; k < Num; ++k) { Green[Lay.RandRange(0, Rows - 2) * Cols + Lay.RandRange(0, Cols - 1)] = true; } // 見始める一番上の列には作らない
	}
	TArray<float> High; TArray<int32> Pick;
	for (int32 i = 0; i < Lots; ++i)
	{
		const float U = (float)(i % Cols) / (Cols - 1), V = (float)(i / Cols) / (Rows - 1);
		High.Add(Shape(Theme, bFlip ? 1 - U : U, V, At) + Lay.FRandRange(-0.15f, 0.15f));
		Pick.Add(Lay.RandHelper(840));
		L.Shade[i] = Lay.RandHelper(6);
	}
	auto Fill = [&](float Lift)
	{
		TArray<int32> T; T.Init(Park, Lots);
		for (int32 i = 0; i < Lots; ++i)
		{
			if (Green[i]) { continue; }
			const TArray<int32>& Of = Kinds(High[i] + Lift);
			for (int32 k = 0; k < Of.Num(); ++k) { T[i] = Of[(Pick[i] + k) % Of.Num()]; if (!((i % Cols && T[i - 1] == T[i]) || (i >= Cols && T[i - Cols] == T[i]))) { break; } }
		}
		return T;
	};
	// 全体を高くしたり低くしたりして、重さをそろえる
	double Best = 1e18; float Lift = 0;
	for (int32 k = -75; k <= 75; ++k)
	{
		L.Type = Fill(k * 0.02f);
		const double Off = FMath::Abs(L.Total(Tons) - Goal);
		if (Off < Best) { Best = Off; Lift = k * 0.02f; }
	}
	L.Type = Fill(Lift);
	// 残りのずれは、似た高さのビルと1棟ずつ入れ替えて詰める
	double Now = L.Total(Tons);
	for (int32 Try = 0; Try < 600 && FMath::Abs(Now - Goal) > Goal * 0.002; ++Try)
	{
		const int32 i = Lay.RandHelper(Lots);
		if (Green[i]) { continue; }
		const TArray<int32>& Of = Kinds(High[i] + Lift + Lay.FRandRange(-0.12f, 0.12f));
		const int32 T = Of[Lay.RandHelper(Of.Num())];
		const double Next = Now - Tons[L.Type[i]] + Tons[T];
		if (FMath::Abs(Next - Goal) < FMath::Abs(Now - Goal) && !Clash(L.Type, i, T)) { L.Type[i] = T; Now = Next; }
	}
	return L;
}

void FLayout::Check(int32 Num, const TArray<double>& Tons)
{
	for (int32 t = 0; t < Tons.Num(); ++t) { UE_LOGF(LogTemp, Display, "SMASH type %d tons=%.0f", t, Tons[t]); }
	double Min = 1e18, Max = 0; int32 Touching = 0, Off = 0, Few = Lots; TSet<uint32> Seen;
	for (int32 n = 1; n <= Num; ++n)
	{
		const FLayout L = Make(n, Tons);
		const double T = L.Total(Tons);
		Min = FMath::Min(Min, T); Max = FMath::Max(Max, T); Off += FMath::Abs(T / Goal - 1) > 0.01;
		int32 Built = 0;
		for (int32 i = 0; i < Lots; ++i) { Touching += Clash(L.Type, i, L.Type[i]); Built += L.Type[i] != Park; }
		Few = FMath::Min(Few, Built);
		Seen.Add(GetArrayHash(L.Type.GetData(), L.Type.Num()));
		if (n <= Themes) { UE_LOGF(LogTemp, Display, "SMASH city %d %ls tons=%.0f buildings=%d", n, L.Name, T, Built); }
		// 海側を下にした地図。数字は重さ（千トン）、--は公園
		for (int32 R = Rows - 1; R >= 0 && n <= Themes; --R)
		{
			FString Line;
			for (int32 C = 0; C < Cols; ++C) { const int32 t = L.Type[R * Cols + C]; Line += t == Park ? FString(TEXT(" --")) : FString::Printf(TEXT(" %2.0f"), Tons[t] / 1000); }
			UE_LOGF(LogTemp, Display, "SMASH map%ls", *Line);
		}
	}
	UE_LOGF(LogTemp, Display, "SMASH citycheck num=%d different=%d tons=%.0f..%.0f off=%d touching=%d fewest=%d", Num, Seen.Num(), Min, Max, Off, Touching, Few);
}
