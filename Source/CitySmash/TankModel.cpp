#include "SmashGame.h"
#include "Shapes.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

// 戦車の形と、履帯・車輪・砲身などの動き。前が+X、足もとが原点。
// 遊ぶときは後ろの上から見るので、背中（機関部・砲塔の後ろ・屋根）を一番作り込む
const FVector ASmashPawn::TankPivot(-40, 0, 330);

namespace
{
	constexpr double TrackY = 262, TrackHalf = 74, SproX = 415, SproZ = 122, SproR = 80, RoadZ = 64, RoadR = 56;
	constexpr int32 Roads = 6, Fine = 1024; // 片側の車輪の数、履帯の道すじの細かさ
	double RoadX(int32 k) { return -290 + k * 116.0; }

	/** 履帯が通る道すじ。車輪をぴったり囲む線を、同じ長さに刻んだもの。前→下→後ろ→上の順に回る */
	struct FLoop
	{
		TArray<FVector2D> P; double Length = 0;
		FLoop()
		{
			const FVector C[] = { { SproX, SproZ, SproR + 6 }, { RoadX(5), RoadZ, RoadR + 6 }, { RoadX(0), RoadZ, RoadR + 6 }, { -SproX, SproZ, SproR + 6 } };
			TArray<FVector2D> Raw; TArray<double> Far;
			for (int32 i = 0; i <= 4096; ++i)
			{
				const double A = -2 * PI * i / 4096; const FVector2D D(FMath::Cos(A), FMath::Sin(A));
				const FVector* Best = &C[0];
				for (const FVector& Q : C) { if (Q.X * D.X + Q.Y * D.Y + Q.Z > Best->X * D.X + Best->Y * D.Y + Best->Z) { Best = &Q; } }
				const FVector2D At(Best->X + D.X * Best->Z, Best->Y + D.Y * Best->Z);
				if (Raw.Num()) { Length += FVector2D::Distance(Raw.Last(), At); }
				Raw.Add(At); Far.Add(Length);
			}
			int32 j = 0;
			for (int32 i = 0; i < Fine; ++i)
			{
				const double S = Length * i / Fine;
				while (j + 2 < Far.Num() && Far[j + 1] < S) { ++j; }
				P.Add(FMath::Lerp(Raw[j], Raw[j + 1], FMath::Clamp((S - Far[j]) / FMath::Max(1e-6, Far[j + 1] - Far[j]), 0.0, 1.0)));
			}
		}
		FVector2D At(double S) const { S = FMath::Fmod(S, Length); if (S < 0) { S += Length; } const double F = S / Length * Fine; const int32 i = (int32)F; return FMath::Lerp(P[i % Fine], P[(i + 1) % Fine], F - i); }
	};
	const FLoop& Loop() { static const FLoop L; return L; }
	constexpr int32 Every = 7; // この枚数ごとに、明るい板を1枚混ぜる。速く走っても、流れる向きが見える
	int32 NumLinks() { return FMath::RoundToInt32(Loop().Length / 40 / Every) * Every; }
}

void ASmashPawn::MakeTank()
{
	struct FPaint { FLinearColor Main, Second, Mark, Glow; };
	const FPaint Paints[] = {
		{ FLinearColor(0.92f, 0.36f, 0.015f, 0.62f), FLinearColor(0.055f, 0.06f, 0.07f, 0.5f), FLinearColor(0.85f, 0.84f, 0.80f, 0.5f), FLinearColor(1, 0.19f, 0.015f, 6.5f) },   // 黄色と黒
		{ FLinearColor(0.075f, 0.082f, 0.095f, 0.6f), FLinearColor(0.90f, 0.22f, 0.01f, 0.6f), FLinearColor(0.90f, 0.22f, 0.01f, 0.5f), FLinearColor(1, 0.19f, 0.015f, 6.5f) },  // 黒とオレンジ
		{ FLinearColor(0.72f, 0.72f, 0.70f, 0.6f), FLinearColor(0.60f, 0.025f, 0.015f, 0.6f), FLinearColor(0.60f, 0.025f, 0.015f, 0.5f), FLinearColor(0.08f, 0.62f, 1, 6.5f) } }; // 白と赤
	int32 Pick = 1; FParse::Value(FCommandLine::Get(), TEXT("-TankPaint="), Pick); // 見比べ用
	const FPaint& C = Paints[FMath::Clamp(Pick, 0, 2)];
	const FLinearColor Dark(0.030f, 0.032f, 0.036f, 0.35f), Black(0.004f, 0.004f, 0.005f, 0), Steel(0.22f, 0.225f, 0.235f, 4.6f), Gun(0.085f, 0.09f, 0.10f, 4.65f), Lamp(1, 0.85f, 0.55f, 2.9f), Tail(1, 0.03f, 0.015f, 6.5f), Lens(0.05f, 0.75f, 1, 6.5f), Hazard(1, 1, 1, 10.5f), Red(0.75f, 0.03f, 0.02f, 0.6f), Rubber(0.022f, 0.022f, 0.024f, 0.1f);

	// 横から見た輪郭（X,Z）を、横幅 Y0〜Y1 に伸ばした板
	auto Slab = [](FShape& B, const TArray<FVector2D>& Side, double Y0, double Y1, double Bevel, const FLinearColor& Color)
	{
		TArray<FVector> P;
		for (const FVector2D& Q : Side) { P.Add(FVector(Q.X, Y0, Q.Y)); P.Add(FVector(Q.X, Y1, Q.Y)); }
		B.Plate(P, Bevel, Color);
	};
	auto Block = [&](FShape& B, const FVector& Mid, const FVector& Half, double Bevel, const FLinearColor& Color)
	{
		Slab(B, { { Mid.X - Half.X, Mid.Z - Half.Z }, { Mid.X + Half.X, Mid.Z - Half.Z }, { Mid.X + Half.X, Mid.Z + Half.Z }, { Mid.X - Half.X, Mid.Z + Half.Z } }, Mid.Y - Half.Y, Mid.Y + Half.Y, Bevel, Color);
	};
	// 傾いた面に貼る板。U・V=板の縦横、N=表
	auto Tile = [](FShape& B, const FVector& Mid, const FVector& U, const FVector& V, double HalfU, double HalfV, double Thick, double Bevel, const FLinearColor& Color)
	{
		const FVector N = (U ^ V).GetSafeNormal(); TArray<FVector> P;
		for (double a : { -1.0, 1.0 }) for (double b : { -1.0, 1.0 }) for (double c : { -0.5, 0.5 }) { P.Add(Mid + U * a * HalfU + V * b * HalfV + N * c * Thick); }
		B.Plate(P, Bevel, Color);
	};
	auto Bolt = [&](FShape& B, const FVector& P, const FVector& N, double R = 5) { B.Tube(P, P + N * R * 0.8, R, Steel, R * 0.8, 6); };

	// ---- 足まわりの骨組み（動かない所）
	FShape Base;
	Slab(Base, { { -470, 150 }, { -440, 70 }, { 400, 70 }, { 470, 130 }, { 470, 200 }, { -470, 200 } }, -188, 188, 10, Dark);
	for (int32 s : { -1, 1 })
	{
		for (int32 k = 0; k < Roads; ++k) { Tile(Base, FVector(RoadX(k) - 26, s * 200, 92), FVector(0.72, 0, -0.69), FVector(0, 1, 0), 46, 12, 22, 3, Gun); }
		for (double X : { -230.0, 0.0, 230.0 }) { Base.Tube(FVector(X, s * 190, 184), FVector(X, s * 318, 184), 14, Gun, -1, 12); } // 履帯の上側を支えるころ
		// 履帯の外を守る厚い板。すき間をあけて並べ、下から車輪をのぞかせる
		for (int32 k = 0; k < 5; ++k)
		{
			const double X = -372 + k * 186;
			const bool bEnd = k == 4;
			Slab(Base, { { X - 88, 118 }, { X - 74, 100 }, { X + (bEnd ? 44 : 74), 100 }, { X + 88, bEnd ? 150 : 118 }, { X + 88, 226 }, { X - 88, 226 } }, s * 344, s * 368, 6, k == 0 ? C.Second : C.Main);
			for (double a : { -66.0, 66.0 }) { Bolt(Base, FVector(X + a, s * 368, 206), FVector(0, s, 0), 7); }
			if (k > 0 && k < 4) { Slab(Base, { { X - 60, 132 }, { X + 60, 132 }, { X + 60, 186 }, { X - 60, 186 } }, s * 366, s * 376, 4, C.Second); }
		}
	}

	// ---- 車体（撃つと揺れる）
	FShape B;
	Slab(B, { { -535, 185 }, { -555, 215 }, { -520, 262 }, { 175, 262 }, { 500, 172 }, { 512, 150 }, { 455, 118 }, { -480, 118 } }, -188, 188, 9, C.Main);
	const FVector Slope = FVector(325, 0, -90).GetSafeNormal(), Up(0.267, 0, 0.964), Right(0, 1, 0);
	for (int32 i = 0; i < 2; ++i) for (int32 j = -1; j <= 1; ++j) // 前の斜めの面に、装甲を重ねる
	{
		const FVector P = FVector(175, 0, 262) + Slope * (92 + i * 142) + Up * 9 + Right * j * 124;
		Tile(B, P, Slope, Right, 64, 57, 20, 5, j == 0 ? C.Second : C.Main);
		for (int32 a : { -1, 1 }) for (int32 b : { -1, 1 }) { Bolt(B, P + Slope * a * 50 + Right * b * 44 + Up * 10, Up, 5); }
	}
	for (int32 s : { -1, 1 })
	{
		// 履帯の上のおおい。前と後ろは斜めに下がる
		Slab(B, { { -560, 196 }, { -520, 252 }, { 165, 252 }, { 440, 226 }, { 575, 160 }, { 566, 148 }, { 432, 210 }, { -500, 210 } }, s * 184, s * 352, 7, C.Main);
		Slab(B, { { -150, 250 }, { -150, 262 }, { 160, 262 }, { 160, 250 } }, s * 214, s * 334, 4, C.Second);
		// 横の道具箱と、予備の履帯
		Block(B, FVector(-250, s * 280, 278), FVector(88, 58, 30), 7, C.Main);
		Block(B, FVector(-250, s * 280, 311), FVector(80, 50, 5), 3, C.Second);
		for (double X : { -300.0, -200.0 }) { Block(B, FVector(X, s * 339, 288), FVector(9, 5, 13), 2, Steel); }
		for (int32 k = 0; k < 4; ++k) { Block(B, FVector(196 + k * 44, s * 272, 254 - k * 4.2), FVector(18, 56, 8), 3, Gun); Block(B, FVector(196 + k * 44, s * 272, 263 - k * 4.2), FVector(5, 52, 5), 1, Steel); }
		// 前の明かり。かごで守る
		Block(B, FVector(405, s * 262, 252), FVector(34, 46, 26), 7, Gun);
		for (double a : { -20.0, 20.0 }) { B.Tube(FVector(438, s * 262 + a, 252), FVector(443, s * 262 + a, 252), 15, Lamp, -1, 16); B.Tube(FVector(430, s * 262 + a, 252), FVector(440, s * 262 + a, 252), 18, Steel, -1, 16); }
		for (double a : { -46.0, 0.0, 46.0 }) { B.Tube(FVector(452, s * 262 + a, 222), FVector(452, s * 262 + a, 284), 3, Steel, -1, 6); }
		for (double z : { 236.0, 268.0 }) { B.Tube(FVector(452, s * 262 - 48, z), FVector(452, s * 262 + 48, z), 3, Steel, -1, 6); }
		// 上へ反った太い排気管。中が赤く光る
		const FVector E0(-420, s * 178, 262), E1(-470, s * 205, 340), E2(-590, s * 215, 392);
		B.Tube(E0, E1, 34, Gun, 34, 18); B.Tube(E1 - (E2 - E1).GetSafeNormal() * 14, E2, 34, Steel, 38, 18);
		const FVector Ed = (E2 - E1).GetSafeNormal();
		B.Tube(E2 - Ed * 26, E2 - Ed * 12, 43, Gun, -1, 18); B.Tube(E2, E2 + Ed * 1.5, 30, Black, -1, 18); B.Tube(E2 + Ed, E2 + Ed * 2.5, 21, C.Glow, -1, 14);
		for (int32 k = 0; k < 4; ++k) { const FVector Q = E1 + Ed * (12 + k * 20); B.Tube(Q, Q + Ed * 9, 40, Dark, -1, 18); }
		// 換気扇のふち。羽根は別の部品で回す
		B.Tube(FVector(-420, s * 82, 256), FVector(-420, s * 82, 266), 80, Gun, -1, 28); B.Tube(FVector(-420, s * 82, 265), FVector(-420, s * 82, 267), 68, Black, -1, 28);
		B.Tube(FVector(-420, s * 82, 266.5), FVector(-420, s * 82, 268), 44, C.Glow, -1, 20);
		for (int32 k = 0; k < 24; ++k) { const double A = k * PI / 12; const FVector D(FMath::Cos(A), FMath::Sin(A), 0); B.Tube(FVector(-420, s * 82, 274) + D * 74, FVector(-420, s * 82, 274) + FVector(FMath::Cos(A + PI / 12), FMath::Sin(A + PI / 12), 0) * 74, 8, Steel, -1, 8); }
		// 後ろの面：尾灯、吸気の格子、けん引のかぎ
		Block(B, FVector(-556, s * 262, 226), FVector(12, 66, 20), 5, Gun);
		Block(B, FVector(-569, s * 262, 232), FVector(3, 54, 6), 1, Tail);
		Block(B, FVector(-569, s * 262, 217), FVector(3, 24, 4), 1, FLinearColor(1, 0.45f, 0.05f, 2.8f));
		B.Tube(FVector(-540, s * 130, 146), FVector(-575, s * 130, 146), 15, Steel, -1, 12); B.Tube(FVector(-572, s * 130 - 22, 146), FVector(-572, s * 130 + 22, 146), 10, Steel, -1, 10);
		// 体当たりの板を支える太い腕と油圧の筒
		Slab(B, { { 420, 96 }, { 420, 150 }, { 590, 132 }, { 590, 92 } }, s * 150, s * 186, 6, C.Second);
		B.Tube(FVector(430, s * 128, 176), FVector(520, s * 128, 158), 17, Gun, -1, 14); B.Tube(FVector(520, s * 128, 158), FVector(592, s * 128, 144), 10, Steel, -1, 12);
	}
	Block(B, FVector(-548, 0, 222), FVector(14, 172, 24), 4, Hazard);
	for (int32 k = 0; k < 7; ++k) { Tile(B, FVector(-318 + 0, -108 + k * 36, 266), FVector(1, 0, 0), FVector(0, 0.8, 0.6), 30, 14, 5, 1, Gun); } // 機関部の格子
	// 体当たりの板。左右へ開いた2枚の厚い刃。下に歯が並ぶ
	for (int32 s : { -1, 1 })
	{
		const FVector Out = FVector(-0.24, s * 0.971, 0), Tall = FVector(-0.16, 0, 0.987);
		const FVector Mid = FVector(640, 0, 122) + Out * 192;
		auto Face = [&](const FVector& Off, double HalfU, double HalfV, double Thick, double Bevel, const FLinearColor& Color)
		{
			const FVector U = Out * s, V = Tall, N = (V ^ U).GetSafeNormal() * ((V ^ U).X > 0 ? 1 : -1); TArray<FVector> P;
			const FVector O = Mid + U * Off.Y + V * Off.Z + N * Off.X;
			for (double a : { -1.0, 1.0 }) for (double b : { -1.0, 1.0 }) for (double c : { -0.5, 0.5 }) { P.Add(O + U * a * HalfU + V * b * HalfV + N * c * Thick); }
			B.Plate(P, Bevel, Color);
		};
		Face(FVector(0, 0, 0), 190, 104, 30, 9, C.Second);
		Face(FVector(18, 0, 34), 176, 34, 12, 4, Hazard);
		Face(FVector(18, 0, -46), 176, 34, 14, 4, Steel);
		Face(FVector(4, 0, 112), 192, 12, 46, 6, Steel);
		for (int32 k = 0; k < 6; ++k) { Face(FVector(22, -160 + k * 64, -98), 21, 26, 34, 7, Steel); }
		for (double a : { -150.0, -50.0, 50.0, 150.0 }) { Face(FVector(-26, a, 0), 7, 92, 34, 3, Gun); }
	}

	// ---- 砲塔。軸が原点
	FShape T;
	T.Tube(FVector(0, 0, -76), FVector(0, 0, -44), 176, Gun, -1, 40);
	auto Mirror = [](TArray<FVector> P) { for (int32 i = 0, n = P.Num(); i < n; ++i) { P.Add(P[i] * FVector(1, -1, 1)); } return P; };
	T.Plate(Mirror({ { 235, 70, -50 }, { 150, 172, -50 }, { -200, 180, -50 }, { -262, 140, -50 }, { 262, 62, 8 }, { 168, 205, 4 }, { -205, 214, 4 }, { -280, 150, 4 }, { 120, 70, 100 }, { 40, 130, 100 }, { -170, 136, 100 }, { -240, 112, 100 } }), 9, C.Main);
	for (int32 s : { -1, 1 })
	{
		auto Side = [s](TArray<FVector> P) { for (FVector& Q : P) { Q.Y *= s; } return P; };
		// ほおの厚い装甲。前へ張り出す
		T.Plate(Side({ { 322, 66, -36 }, { 322, 66, 14 }, { 196, 232, -40 }, { 196, 232, 14 }, { 60, 240, -36 }, { 60, 240, 12 }, { 172, 78, 84 }, { 78, 168, 76 }, { 40, 176, 72 }, { 120, 80, 70 }, { 150, 100, -40 } }), 8, C.Second);
		T.Plate(Side({ { 262, 118, 38 }, { 246, 138, 38 }, { 176, 96, 86 }, { 160, 118, 82 }, { 262, 118, 46 }, { 246, 138, 46 }, { 176, 96, 94 }, { 160, 118, 90 } }), 3, C.Mark); // 白い斜めの帯
		// 発煙弾の筒
		for (int32 k = 0; k < 4; ++k) { const FVector P(30 - k * 34, s * 214, 40), D = FVector(0.55, s * 0.62, 0.56); T.Tube(P, P + D * 52, 13, Gun, -1, 12); T.Tube(P + D * 50, P + D * 53, 9, Black, -1, 10); }
		Block(T, FVector(-22, s * 208, 34), FVector(74, 12, 14), 3, Dark);
		// 後ろの物入れのかご
		for (double z : { 10.0, 44.0, 78.0 }) { T.Tube(FVector(-285, s * 176, z), FVector(-430, s * 170, z), 5, Steel, -1, 8); }
		for (double x : { -300.0, -365.0, -430.0 }) { T.Tube(FVector(x, s * 173, 6), FVector(x, s * 173, 80), 5, Steel, -1, 8); }
		// 長いアンテナ
		T.Tube(FVector(-255, s * 120, 96), FVector(-255, s * 120, 116), 10, Gun, 7, 10); T.Tube(FVector(-255, s * 120, 116), FVector(-330, s * 126, 470), 3.2, Steel, 1.4, 6); T.Tube(FVector(-328, s * 126, 462), FVector(-331, s * 126, 478), 6, Tail, -1, 8);
	}
	// 砲塔の後ろ。弾の箱と、熱を逃がす光るすき間（いつも画面に見える所）
	T.Plate({ { -250, -150, -22 }, { -250, 150, -22 }, { -400, -140, -8 }, { -400, 140, -8 }, { -420, -132, 26 }, { -420, 132, 26 }, { -400, -128, 88 }, { -400, 128, 88 }, { -235, -130, 92 }, { -235, 130, 92 } }, 8, C.Second);
	for (int32 k = 0; k < 3; ++k) { Block(T, FVector(-412 + k * 3, 0, 20 + k * 21), FVector(10, 104, 7), 2, Gun); Block(T, FVector(-417 + k * 5.5, 0, 30.5 + k * 21), FVector(7, 98, 2.6), 0, C.Glow); }
	for (double y : { -66.0, 66.0 }) { Block(T, FVector(-318, y, 92), FVector(62, 54, 7), 4, C.Main); for (double x : { -368.0, -268.0 }) { Bolt(T, FVector(x, y - 40, 99), FVector(0, 0, 1), 5); Bolt(T, FVector(x, y + 40, 99), FVector(0, 0, 1), 5); } }
	// 屋根の番号 07。後ろから読める向き
	auto Digit = [&](double Y, uint8 Seg)
	{
		const double H = 34, W = 22, Z = 101.5, X0 = -95; // 上・右上・右下・下・左下・左上・中
		const FVector2D M[7] = { { H, 0 }, { H / 2, W }, { -H / 2, W }, { -H, 0 }, { -H / 2, -W }, { H / 2, -W }, { 0, 0 } };
		for (int32 k = 0; k < 7; ++k) { if (Seg >> k & 1) { const bool bFlat = k == 0 || k == 3 || k == 6; T.Box(FVector(X0 + M[k].X, Y + M[k].Y, Z), FVector(bFlat ? 6 : H / 2 + 6, bFlat ? W + 6 : 6, 1.5), C.Mark); } }
	};
	Digit(-98, 0b0111111); Digit(-34, 0b0000111);
	// 車長のハッチと、屋根の回転機関砲
	T.Tube(FVector(-70, 68, 98), FVector(-70, 68, 118), 56, Gun, 52, 26); T.Tube(FVector(-70, 68, 118), FVector(-70, 68, 126), 44, C.Main, 38, 24);
	for (int32 k = 0; k < 8; ++k) { const FVector D = FRotator(0, k * 45, 0).Vector(); Tile(T, FVector(-70, 68, 113) + D * 55, FVector(0, 0, 1), FVector(-D.Y, D.X, 0), 6, 12, 6, 1, k % 2 ? Black : Lens); }
	T.Tube(FVector(30, 78, 98), FVector(30, 78, 128), 17, Gun, -1, 16); Block(T, FVector(24, 78, 142), FVector(46, 20, 17), 5, C.Second); Block(T, FVector(6, 108, 140), FVector(24, 12, 20), 3, Gun);
	for (int32 k = 0; k < 6; ++k) { const double A = k * PI / 3; const FVector D(0, FMath::Cos(A) * 9, FMath::Sin(A) * 9); T.Tube(FVector(66, 78, 142) + D, FVector(190, 78, 142) + D, 4, Steel, -1, 8); }
	T.Tube(FVector(116, 78, 142), FVector(124, 78, 142), 16, Gun, -1, 14); T.Tube(FVector(178, 78, 142), FVector(186, 78, 142), 15, Gun, -1, 14);
	// 照準器
	Block(T, FVector(66, -78, 120), FVector(38, 32, 24), 7, C.Second); T.Tube(FVector(104, -78, 122), FVector(106, -78, 122), 17, Lens, -1, 18); T.Tube(FVector(96, -78, 122), FVector(105, -78, 122), 21, Gun, -1, 18);

	// ---- 主砲。撃つと後ろへ下がり、すき間の光が明るくなる
	FShape G;
	const double Far = 230; // 先端の部品をまとめて前へ送る長さ
	G.Plate({ { 170, -82, -50 }, { 170, 82, -50 }, { 170, -82, 56 }, { 170, 82, 56 }, { 330, -60, -44 }, { 330, 60, -44 }, { 330, -60, 46 }, { 330, 60, 46 } }, 9, Gun);
	G.Tube(FVector(300, 0, 0), FVector(540, 0, 0), 52, C.Main, 47, 28); for (double x : { 334.0, 430.0, 526.0 }) { G.Tube(FVector(x, 0, 0), FVector(x + 14, 0, 0), 58, Steel, -1, 28); }
	G.Tube(FVector(500, 0, 0), FVector(790 + Far, 0, 0), 26, Gun, -1, 20);
	for (int32 k = 0; k < 9; ++k) { G.Tube(FVector(572 + k * 38, 0, 0), FVector(588 + k * 38, 0, 0), 33, C.Glow, -1, 20); }
	for (int32 s : { -1, 1 })
	{
		Slab(G, { { 520, s * 29 }, { 520, s * 54 }, { 560, s * 62 }, { 690 + Far, s * 52 }, { 690 + Far, s * 29 } }, -24, 24, 5, C.Second);
		Slab(G, { { 550, -10 }, { 690 + Far, -10 }, { 690 + Far, 10 }, { 550, 10 } }, s * 30, s * 48, 4, Gun);
		for (int32 k = 0; k < 4; ++k) { Slab(G, { { 590 + k * 80, s * 50 }, { 606 + k * 80, s * 50 }, { 606 + k * 80, s * 66 }, { 590 + k * 80, s * 66 } }, -29, 29, 3, Steel); }
	}
	Slab(G, { { 676 + Far, -52 }, { 700 + Far, -68 }, { 786 + Far, -64 }, { 800 + Far, -44 }, { 800 + Far, 44 }, { 786 + Far, 64 }, { 700 + Far, 68 }, { 676 + Far, 52 } }, -62, 62, 10, C.Main);
	for (int32 s : { -1, 1 }) for (double x : { 718.0 + Far, 752.0 + Far }) { Slab(G, { { x - 9, -40 }, { x + 9, -40 }, { x + 9, 40 }, { x - 9, 40 } }, s * 62, s * 63.5, 0, Black); Slab(G, { { x - 9, s * 62 }, { x + 9, s * 62 }, { x + 9, s * 68.5 }, { x - 9, s * 68.5 } }, -40, 40, 0, Black); }
	G.Tube(FVector(796 + Far, 0, 0), FVector(803 + Far, 0, 0), 40, Steel, -1, 28); G.Tube(FVector(802 + Far, 0, 0), FVector(804.5 + Far, 0, 0), 31, Black, -1, 24);

	// ---- 動く部品
	FShape K; // 履帯の1枚。上が外側
	Block(K, FVector(0, 0, -3), FVector(17.5, TrackHalf, 6), 3, Gun);
	Block(K, FVector(0, 0, 6), FVector(5, TrackHalf - 5, 6), 2, Steel);
	for (double y : { -40.0, 40.0 }) { Block(K, FVector(0, y, 5), FVector(12, 21, 5), 3, Rubber); }
	for (double y : { -TrackHalf, TrackHalf }) { Block(K, FVector(20, y * 0.93, -3), FVector(8, 9, 8), 2, Steel); }
	FShape J; // 数枚おきに混ぜる明るい板
	Block(J, FVector(0, 0, -2), FVector(17.5, TrackHalf + 3, 7), 3, Steel);
	Block(J, FVector(0, 0, 8), FVector(8, TrackHalf, 7), 2, FLinearColor(0.45f, 0.44f, 0.42f, 4.7f));
	FShape W; // 車輪。向きは左右で同じ（両面に作る）
	W.Tube(FVector(0, -52, 0), FVector(0, 52, 0), RoadR, Rubber, -1, 32);
	FShape R; // 前後の歯車
	R.Tube(FVector(0, -46, 0), FVector(0, 46, 0), SproR - 14, Gun, -1, 32);
	for (int32 s : { -1, 1 })
	{
		const FVector N(0, s, 0);
		W.Tube(N * 50, N * 56, RoadR - 11, C.Main, RoadR - 15, 32); W.Tube(N * 55, N * 58, RoadR - 24, Gun, -1, 24); W.Tube(N * 56, N * 70, 15, C.Second, 11, 16);
		for (int32 k = 0; k < 8; ++k) { const double A = k * PI / 4; Bolt(W, N * 57 + FVector(FMath::Cos(A), 0, FMath::Sin(A)) * 24, N, 5); }
		for (int32 k = 0; k < 5; ++k) { const double A = k * PI * 0.4; W.Tube(N * 55.5 + FVector(FMath::Cos(A), 0, FMath::Sin(A)) * 38, N * 57 + FVector(FMath::Cos(A), 0, FMath::Sin(A)) * 38, 5, Black, -1, 10); }
		R.Tube(N * 46, N * 54, SproR - 22, C.Main, SproR - 28, 28); R.Tube(N * 53, N * 74, 24, Gun, 18, 18);
		for (int32 k = 0; k < 12; ++k)
		{
			const double A = k * PI / 6; const FVector D(FMath::Cos(A), 0, FMath::Sin(A));
			Tile(R, D * (SproR - 9) + N * 40, D, N, 13, 7, 17, 3, Steel);
			if (k % 2) { Bolt(R, N * 53 + D * 40, N, 7); } else { R.Tube(N * 53.5 + D * 40, N * 55 + D * 40, 9, Black, -1, 12); }
		}
	}
	FShape F; // 換気扇の羽根
	F.Tube(FVector(0, 0, -3), FVector(0, 0, 7), 17, Steel, 12, 16);
	for (int32 k = 0; k < 7; ++k) { const FVector D = FRotator(0, k * 360.0 / 7, 0).Vector(); F.Wing(D * 12, D * 67, FVector(-D.Y, D.X, 0.55), 20, 34, 3, Gun); }
	FShape S; // 砲弾
	S.Body({ { 150, 0, 3, 3 }, { 90, 0, 24, 24 }, { 20, 0, 36, 36 }, { -90, 0, 38, 38 }, { -100, 0, 30, 30 } }, [&](const FVector& P, const FVector&) { return P.X > 25 ? Red : P.X < -60 ? FLinearColor(0.95f, 0.42f, 0.03f, 0.75f) : FLinearColor(0.30f, 0.31f, 0.33f, 0.6f); }, 18, 4);
	ShellMesh = S.Make(this);

	// ---- 組み立て
	const TCHAR* Paint = TEXT("/Game/M_Tank.M_Tank");
	TankBody = GetWorld()->SpawnActor<AActor>();
	TankParts.Reset();
	auto Join = [&](UStaticMeshComponent* P, USceneComponent* To, const FShape& Shape, const FVector& At)
	{
		if (To) { P->SetupAttachment(To); } else { TankBody->SetRootComponent(P); }
		P->SetMobility(EComponentMobility::Movable);
		P->SetStaticMesh(Shape.Make(this, Paint));
		P->SetCollisionProfileName(TEXT("NoCollision"));
		P->SetRelativeLocation(At);
		P->RegisterComponent();
		TankParts.Add(P);
	};
	auto Part = [&](USceneComponent* To, const FShape& Shape, const FVector& At) { UStaticMeshComponent* P = NewObject<UStaticMeshComponent>(TankBody); Join(P, To, Shape, At); return P; };
	auto Many = [&](USceneComponent* To, const FShape& Shape, int32 Num)
	{
		UInstancedStaticMeshComponent* P = NewObject<UInstancedStaticMeshComponent>(TankBody);
		Join(P, To, Shape, FVector::ZeroVector);
		TArray<FTransform> At; At.Init(FTransform::Identity, Num); P->AddInstances(At, false);
		return P;
	};
	USceneComponent* Root = Part(nullptr, Base, FVector::ZeroVector);
	TankUpper = Part(Root, B, FVector::ZeroVector);
	Turret = Part(TankUpper, T, TankPivot);
	Barrel = Part(Turret, G, FVector::ZeroVector);
	TankLinks = Many(Root, K, NumLinks() / Every * (Every - 1) * 2);
	TankPads = Many(Root, J, NumLinks() / Every * 2);
	TankWheels = Many(Root, W, Roads * 2);
	TankGears = Many(Root, R, 4);
	TankFans = Many(TankUpper, F, 2);
	TankLamp = NewObject<UPointLightComponent>(TankBody);
	TankLamp->SetupAttachment(Root);
	TankLamp->bUseInverseSquaredFalloff = false; TankLamp->LightFalloffExponent = 1.5f;
	TankLamp->SetIntensity(5); TankLamp->SetAttenuationRadius(2600); TankLamp->SetLightColor(FLinearColor(1, 0.86f, 0.66f)); TankLamp->SetCastShadows(false);
	TankLamp->SetRelativeLocation(FVector(1000, 0, 950));
	TankLamp->SetSpecularScale(0.1f); // 屋根が白く光って、塗装の色が飛ばないようにする
	TankLamp->RegisterComponent();
	TankBody->SetActorHiddenInGame(true);
	TurnTracks(0, 0);
}

/** 履帯と車輪を、左右それぞれ進んだぶんだけ回す */
void ASmashPawn::TurnTracks(double Left, double Right)
{
	const FLoop& L = Loop();
	const int32 Num = NumLinks();
	double* Gone = Drive.Gone;
	Gone[0] = FMath::Fmod(Gone[0] + Left, L.Length * 1000); Gone[1] = FMath::Fmod(Gone[1] + Right, L.Length * 1000);
	TArray<FTransform> Link, Pad, Wheel, Gear;
	for (int32 s = 0; s < 2; ++s)
	{
		const double Y = s ? TrackY : -TrackY;
		for (int32 k = 0; k < Num; ++k)
		{
			const double At = L.Length * k / Num + Gone[s];
			const FVector2D P = L.At(At), D = (L.At(At + 6) - L.At(At - 6)).GetSafeNormal();
			(k % Every ? Link : Pad).Add(FTransform(FRotationMatrix::MakeFromXY(FVector(D.X, 0, D.Y), FVector(0, -1, 0)).ToQuat(), FVector(P.X, Y, P.Y)));
		}
		auto Spin = [&](double R) { return FQuat(FVector(0, 1, 0), FMath::Fmod(Gone[s] / R, 2 * PI)); };
		for (int32 k = 0; k < Roads; ++k) { Wheel.Add(FTransform(Spin(RoadR), FVector(RoadX(k), Y, RoadZ))); }
		for (double X : { SproX, -SproX }) { Gear.Add(FTransform(Spin(SproR), FVector(X, Y, SproZ))); }
	}
	TankLinks->BatchUpdateInstancesTransforms(0, Link, false, true, true);
	TankPads->BatchUpdateInstancesTransforms(0, Pad, false, true, true);
	TankWheels->BatchUpdateInstancesTransforms(0, Wheel, false, true, true);
	TankGears->BatchUpdateInstancesTransforms(0, Gear, false, true, true);
}

void ASmashPawn::PoseTank(const FVector& At, const FRotator& GunAt, const FQuat& Hull)
{
	const FVector Foot = At - Hull.RotateVector(TankPivot), Old = TankBody->GetActorLocation();
	const FQuat Was = TankBody->GetActorQuat();
	TankBody->SetActorLocationAndRotation(Foot, Hull);
	// 動いた量から履帯を回す。見直しで流すときも同じように回る
	const double Went = (Foot - Old) | Hull.GetForwardVector(), Turn = FMath::DegreesToRadians(FMath::FindDeltaAngleDegrees(Was.Rotator().Yaw, Hull.Rotator().Yaw)) * TrackY;
	if (FMath::Abs(Went) < 1500 && (FMath::Abs(Went) > 0.01 || FMath::Abs(Turn) > 0.01)) { TurnTracks(Went + Turn, Went - Turn); }
	const FRotator R = Hull.UnrotateVector(GunAt.Vector()).Rotation();
	TankUpper->SetRelativeRotation(FRotator(Drive.Rock.X, 0, Drive.Rock.Y));
	Turret->SetRelativeRotation(FRotator(0, R.Yaw, 0));
	Barrel->SetRelativeRotation(FRotator(R.Pitch, 0, 0));
	Barrel->SetRelativeLocation(FRotator(R.Pitch, 0, 0).Vector() * -150 * Drive.Kick);
	Cast<UStaticMeshComponent>(Barrel)->SetCustomPrimitiveDataFloat(1, Drive.Kick);
	const double Fan = FMath::Fmod(GetWorld()->GetTimeSeconds() * 900, 360.0);
	TArray<FTransform> Fans;
	for (int32 s : { -1, 1 }) { Fans.Add(FTransform(FRotator(0, Fan * s, 0), FVector(-420, s * 82, 271))); }
	TankFans->BatchUpdateInstancesTransforms(0, Fans, false, true, true);
}
