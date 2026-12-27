// 街ごとの目玉の建物。形はここで組み立て、点数・爆発・軽い崩れ方はふつうのビルと同じ仕組みに乗せる。
// ちがうのは部品（FPart）ごとの崩れ方だけ：長いまま倒れる、転がる、次々に倒れる、爆発する
#include "City.h"
#include "Tower.h"

namespace
{
	constexpr double Tau = 2 * PI, G2 = 980;
	constexpr double Worth = 32e6; // 目玉1つの重さ（kg）。一番大きいビルより重くして、点を高くする
	constexpr int32 Plain = -1, Windows = 0, Brick = 1, Glass = 2, Pillars = 3, Glow = 5;
	FLinearColor Rainbow(int32 k)
	{
		static const FLinearColor C[] = { { 0.55f, 0.03f, 0.02f }, { 0.70f, 0.18f, 0.01f }, { 0.68f, 0.42f, 0.02f }, { 0.07f, 0.34f, 0.05f }, { 0.02f, 0.18f, 0.55f }, { 0.24f, 0.04f, 0.36f } };
		return C[((k % 6) + 6) % 6];
	}

	/** 部材を組み立てる道具 */
	struct FKit
	{
		UTowerType& T;
		int32 Base = 0;

		int32 Part(const FPart& P) { return T.Parts.Add(P); }
		void Add(FElement&& E)
		{
			E.Mass = E.Half.X * E.Half.Y * E.Half.Z * 8e-6f * 2400;
			E.Storey = FMath::Clamp(FMath::FloorToInt32(E.Center.Z / 350), 0, 200);
			E.Links = { Base }; // 壊れるまでは、全部を土台につないでおく
			const int32 New = T.Elements.Add(MoveTemp(E));
			T.Elements[Base].Links.Add(New);
		}
		/** 8つの角でできた立体。0〜3が下の面、4〜7がその真上 */
		void Hex(int32 Part, const FVector (&P)[8], const FLinearColor& Color, int32 Skin = Plain, EKind Kind = EKind::Column)
		{
			FBox B(ForceInit);
			for (const FVector& Q : P) { B += Q; }
			FElement E; E.Kind = Kind; E.Center = B.GetCenter(); E.Half = FVector::Max(B.GetExtent(), FVector(4)); E.Part = Part; E.Color = Color; E.Skin = Skin;
			FVector Mid = FVector::ZeroVector;
			for (const FVector& Q : P) { Mid += Q / 8; }
			static const int32 F[6][4] = { { 0, 1, 2, 3 }, { 4, 5, 6, 7 }, { 0, 1, 5, 4 }, { 1, 2, 6, 5 }, { 2, 3, 7, 6 }, { 3, 0, 4, 7 } };
			for (const auto& Q : F)
			{
				FVector N = ((P[Q[2]] - P[Q[0]]) ^ (P[Q[3]] - P[Q[1]])).GetSafeNormal();
				if (N.IsNearlyZero()) { continue; }
				if ((N | ((P[Q[0]] + P[Q[2]]) / 2 - Mid)) < 0) { N = -N; }
				double D = -1e9;
				for (int32 k : Q) { D = FMath::Max(D, N | (P[k] - E.Center)); }
				E.Cuts.Add(FVector4(N, D));
			}
			Add(MoveTemp(E));
		}
		void Box(int32 Part, const FVector& Center, const FVector& Half, const FLinearColor& Color, int32 Skin = Plain, EKind Kind = EKind::Column)
		{
			FElement E; E.Kind = Kind; E.Center = Center; E.Half = Half; E.Part = Part; E.Color = Color; E.Skin = Skin;
			Add(MoveTemp(E));
		}
		/** AからBへ伸びる角材を、Num本に分けて。Sideの向きの半分の幅Wと、それと直角の向きの半分の厚みH */
		void Beam(int32 Part, const FVector& A, const FVector& B, const FVector& Side, double W, double H, int32 Num, TFunctionRef<FLinearColor(int32)> Color, int32 Skin = Plain)
		{
			const FVector D = (B - A).GetSafeNormal(), S = (Side - D * (Side | D)).GetSafeNormal() * W, U = (D ^ S).GetSafeNormal() * H;
			for (int32 k = 0; k < Num; ++k)
			{
				const FVector P = FMath::Lerp(A, B, (double)k / Num), Q = FMath::Lerp(A, B, (k + 1.0) / Num);
				Hex(Part, { P - S - U, P + S - U, P + S + U, P - S + U, Q - S - U, Q + S - U, Q + S + U, Q - S + U }, Color(k), Skin);
			}
		}
		/** 輪切り1段。角度 A0〜A1（度）を Num 個に分ける。内側の半径が0なら中まで詰まった形。Flatで前後につぶす */
		void Ring(int32 Part, const FVector& At, double Z0, double Z1, double R0, double R1, double In0, double In1, int32 Num, TFunctionRef<FLinearColor(int32)> Color, int32 Skin = Plain, EKind Kind = EKind::Column, double A0 = 0, double A1 = 360, double Flat = 1)
		{
			auto P = [&](double A, double R, double Z) { const double T0 = FMath::DegreesToRadians(A); return At + FVector(FMath::Cos(T0) * R, FMath::Sin(T0) * R * Flat, Z); };
			for (int32 k = 0; k < Num; ++k)
			{
				const double A = FMath::Lerp(A0, A1, (double)k / Num), B = FMath::Lerp(A0, A1, (k + 1.0) / Num), I0 = FMath::Max(6.0, In0), I1 = FMath::Max(6.0, In1);
				Hex(Part, { P(A, I0, Z0), P(A, R0, Z0), P(B, R0, Z0), P(B, I0, Z0), P(A, I1, Z1), P(A, R1, Z1), P(B, R1, Z1), P(B, I1, Z1) }, Color(k), Skin, Kind);
			}
		}
		/** 玉の表面。緯度 V0〜V1（度、-90が下）を Rows 段、1段を Num 枚に */
		void Ball(int32 Part, const FVector& At, double R, double Thick, int32 Num, int32 Rows, double V0, double V1, TFunctionRef<FLinearColor(int32, int32)> Color, TFunctionRef<int32(int32)> Skin, EKind Kind = EKind::Panel)
		{
			for (int32 r = 0; r < Rows; ++r)
			{
				const double A = FMath::DegreesToRadians(FMath::Lerp(V0, V1, (double)r / Rows)), B = FMath::DegreesToRadians(FMath::Lerp(V0, V1, (r + 1.0) / Rows));
				const double In = R - Thick;
				auto P = [&](double Lat, double Lon, double Q) { return At + FVector(FMath::Cos(Lon) * FMath::Max(0.02, FMath::Cos(Lat)), FMath::Sin(Lon) * FMath::Max(0.02, FMath::Cos(Lat)), FMath::Sin(Lat)) * Q; };
				for (int32 k = 0; k < Num; ++k)
				{
					const double X = Tau * k / Num, Y = Tau * (k + 1) / Num;
					// 0〜3が内側の面、4〜7が外側の面
					Hex(Part, { P(A, X, In), P(A, Y, In), P(B, Y, In), P(B, X, In), P(A, X, R), P(A, Y, R), P(B, Y, R), P(B, X, R) }, Color(r, k), Skin(r), Kind);
				}
			}
		}
		/** 高さZまでの、中心から壁までの長さ（倒れてきた物が触れたかどうかに使う） */
		void Wide(double Z, double X, double Y) { const int32 N = FMath::Max(1, FMath::CeilToInt32(Z / 350)); while (T.Girth.Num() < N) { T.Girth.Add(FVector2D(X, Y)); } }
		void Finish()
		{
			int32 Top = 1;
			double Sum = 0;
			for (const FElement& E : T.Elements) { if (E.Kind != EKind::Foundation) { Sum += E.Mass; Top = FMath::Max(Top, E.Storey + 1); } }
			while (T.Girth.Num() < Top) { const FVector2D Last = T.Girth.Last(); T.Girth.Add(Last); }
			T.Floors = T.Girth.Num();
			T.Above.Init(0, T.Floors + 1);
			for (FElement& E : T.Elements) { if (E.Kind != EKind::Foundation) { E.Mass *= Worth / Sum; T.Above[0] += E.Mass; } }
		}
	};
	auto Same = [](const FLinearColor& C) { return [C](int32) { return C; }; };

	/** 高い円筒（煙突・灯台・塔）。段ごとに色を変えられる */
	void Stack(FKit& K, int32 Part, const FVector& At, double Z0, double Z1, double R0, double R1, int32 Sides, double Step, TFunctionRef<FLinearColor(int32)> Color, int32 Skin = Plain)
	{
		const int32 N = FMath::Max(1, FMath::RoundToInt32((Z1 - Z0) / Step));
		for (int32 k = 0; k < N; ++k)
		{
			const double A = (double)k / N, B = (k + 1.0) / N;
			K.Ring(Part, At, FMath::Lerp(Z0, Z1, A), FMath::Lerp(Z0, Z1, B), FMath::Lerp(R0, R1, A), FMath::Lerp(R0, R1, B), 0, 0, Sides, Same(Color(k)), Skin);
		}
	}

	/** 立った輪（観覧車・大輪）の、輪の面の中での位置。Aは真上から進む向きへ測る角度 */
	struct FHoop
	{
		FVector Mid, Ahead, Side;
		FHoop(double Z, double Yaw) : Mid(0, 0, Z), Ahead(FRotator(0, Yaw, 0).Vector()), Side(FVector::UpVector ^ Ahead) {}
		FVector At(double A, double R, double S) const { return Mid + (FVector::UpVector * FMath::Cos(A) + Ahead * FMath::Sin(A)) * R + Side * S; }
	};
	constexpr double HoopYaw = -45; // 見始める所から正面に見え、坂を下る向き
}

void UTowerType::MakeLandmark()
{
	{
		FElement E; E.Kind = EKind::Foundation; E.Storey = -1; E.Center = FVector(0, 0, -60); E.Half = FVector(900, 900, 40);
		Elements.Add(E);
	}
	FKit K{ *this };
	const FLinearColor Stone(0.62f, 0.58f, 0.50f), White(0.80f, 0.79f, 0.76f), Iron(0.16f, 0.17f, 0.19f), Plaza(0.50f, 0.47f, 0.42f), Lamp(1, 0.74f, 0.36f), Red(0.45f, 0.022f, 0.012f);
	const FPad One{ false, FVector(0, 0, 14), FVector(1430, 1090, 6), Plaza }, Two{ false, FVector(0, 0, 14), FVector(3230, 1090, 6), Plaza };

	switch (Design.Mark)
	{
	case 0:
	{
		Name = TEXT("三本煙突の工場"); Words = TEXT("煙突が倒れる！");
		Pads.Add(One);
		FPart Hall; Hall.Weak = 0.45f;
		const int32 H = K.Part(Hall);
		const FLinearColor Wall(0.26f, 0.055f, 0.03f);
		for (int32 z = 0; z < 2; ++z)
		{
			const double Z = 300 + z * 600;
			for (int32 i = 0; i < 5; ++i) for (int32 s : { -1, 1 }) { K.Box(H, FVector(-1040 + i * 520, s * 880, Z), FVector(258, 40, 298), Wall, Brick); }
			for (int32 i = 0; i < 3; ++i) for (int32 s : { -1, 1 }) { K.Box(H, FVector(s * 1260, -560 + i * 560, Z), FVector(40, 278, 298), Wall, Brick); }
		}
		for (int32 i = 0; i < 5; ++i) for (int32 j = 0; j < 3; ++j) { K.Box(H, FVector(-1040 + i * 520, -600 + j * 600, 1225), FVector(258, 298, 25), FLinearColor(0.33f, 0.32f, 0.30f)); }
		const FVector Foot[] = { FVector(-820, 250, 0), FVector(0, -300, 0), FVector(820, 250, 0) };
		const double Tall[] = { 9000, 10400, 8200 };
		for (int32 c = 0; c < 3; ++c)
		{
			FPart P; P.Act = EAct::Topple; P.Mid = Foot[c]; P.R = 270; P.Weak = 0.06f;
			const int32 S = K.Part(P);
			const int32 N = FMath::RoundToInt32(Tall[c] / 650);
			Stack(K, S, Foot[c], 0, Tall[c], 290, 190, 8, 650, [&](int32 k) { return k == N - 2 || k == N - 4 ? White : k == N - 3 ? Red : FLinearColor(0.27f, 0.06f, 0.03f); });
			K.Ring(S, Foot[c], Tall[c], Tall[c] + 180, 240, 240, 120, 120, 8, Same(Iron));
			K.Ring(S, Foot[c], Tall[c] - 1500, Tall[c] - 1420, 260, 260, 150, 150, 8, Same(FLinearColor(1, 0.12f, 0.05f)), Glow); // 夜の赤い灯
		}
		K.Wide(1250, 1290, 920); K.Wide(10400, 1100, 560);
		break;
	}
	case 1:
	{
		Name = TEXT("ガラス玉の展望塔"); Words = TEXT("ガラス玉が落ちる！");
		Pads.Add(One);
		FPart P; P.Act = EAct::Topple; P.R = 420; P.Weak = 0.06f;
		const int32 S = K.Part(P);
		Stack(K, S, FVector::ZeroVector, 0, 9200, 460, 300, 8, 700, [&](int32 k) { return k % 2 ? White : White * 0.86f; });
		K.Ring(S, FVector::ZeroVector, 0, 420, 900, 820, 460, 460, 12, Same(Stone));
		K.Ring(S, FVector::ZeroVector, 8700, 9250, 520, 980, 0, 0, 10, Same(Iron));
		const double R = 1420;
		FPart B; B.Act = EAct::Roll; B.On = { S }; B.Mid = FVector(0, 0, 9200 + R * 0.95); B.R = R; B.Weak = 0.3f;
		const int32 Q = K.Part(B);
		K.Ball(Q, B.Mid, R, 110, 14, 8, -90, 90, [&](int32 r, int32 k) { return r == 3 || r == 4 ? (r == 3 ? FLinearColor(0.04f, 0.42f, 0.62f) : White) : FLinearColor(0.20f, 0.42f, 0.52f); }, [](int32 r) { return r == 3 ? Glow : r == 4 ? Plain : Glass; });
		for (double Z : { -700.0, 0.0, 650.0 }) { const double W = FMath::Sqrt(R * R - Z * Z) - 130; K.Ring(Q, B.Mid, Z - 25, Z + 25, W, W, 0, 0, 7, Same(Stone)); }
		K.Wide(9200, 460, 460); K.Wide(12000, 1300, 1300);
		break;
	}
	case 2:
	{
		Name = TEXT("大観覧車"); Words = TEXT("観覧車が転がり出した！");
		Pads.Add(One);
		const double R = 3000, Z = 3560;
		const FHoop H(Z, HoopYaw);
		FPart L; L.Weak = 0.10f;
		const int32 S = K.Part(L);
		for (int32 s : { -1, 1 })
		{
			for (int32 a : { -1, 1 }) { K.Beam(S, H.Side * s * 620 + H.Ahead * a * 1050, H.Mid + H.Side * s * 400, H.Side, 85, 100, 7, Same(White)); }
			K.Beam(S, H.Side * s * 540 - H.Ahead * 760 + FVector(0, 0, 1000), H.Side * s * 540 + H.Ahead * 760 + FVector(0, 0, 1000), H.Side, 50, 50, 3, Same(White));
		}
		K.Box(S, FVector(0, 0, 90), FVector(700, 700, 90), Stone);
		FPart W; W.Act = EAct::Roll; W.On = { S }; W.Mid = H.Mid; W.R = R + 230; W.Weak = 0.25f; W.bWheel = true; W.Face = HoopYaw;
		const int32 Q = K.Part(W);
		constexpr int32 N = 24;
		for (int32 k = 0; k < N; ++k)
		{
			const double A = Tau * k / N, B = Tau * (k + 1) / N;
			for (int32 s : { -1, 1 })
			{
				auto P = [&](double T0, double X, double Y) { return H.At(T0, X, s * 210 + Y); };
				K.Hex(Q, { P(A, R - 70, -45), P(A, R + 70, -45), P(A, R + 70, 45), P(A, R - 70, 45), P(B, R - 70, -45), P(B, R + 70, -45), P(B, R + 70, 45), P(B, R - 70, 45) }, FMath::Lerp(Rainbow(k / 4), White, 0.08f), Glow);
				if (k % 2 == 0) { K.Beam(Q, H.At(A, 260, s * 170), H.At(A, R - 60, s * 200), H.Side, 26, 26, 3, Same(White)); }
			}
			K.Beam(Q, H.At(A, R, -170), H.At(A, R, 170), H.Ahead, 36, 36, 1, Same(White));
			if (k % 2) { K.Box(Q, H.At(A, R, 0) - FVector(0, 0, 40), FVector(165, 165, 190), Rainbow(k / 2), k % 4 == 1 ? Windows : Glass, EKind::Panel); }
		}
		for (int32 k = 0; k < 8; ++k)
		{
			const double A = Tau * k / 8, B = Tau * (k + 1) / 8;
			K.Hex(Q, { H.At(A, 6, -300), H.At(A, 330, -300), H.At(B, 330, -300), H.At(B, 6, -300), H.At(A, 6, 300), H.At(A, 330, 300), H.At(B, 330, 300), H.At(B, 6, 300) }, Rainbow(0));
		}
		K.Wide(3500, 900, 900); K.Wide(6800, 500, 500);
		break;
	}
	case 3:
	{
		Name = TEXT("スタジアム"); Words = TEXT("スタジアムが崩れていく！");
		const double X = 3150, Flat = 0.57;
		Pads.Add({ true, FVector(0, 0, -150), FVector(X + 260, X * Flat + 230, 330), Plaza });
		Pads.Add({ true, FVector(0, 0, 184), FVector(1780, 860, 6), FLinearColor(0.16f, 0.42f, 0.10f) });
		Pads.Add({ false, FVector(0, 0, 192), FVector(1150, 560, 3), FLinearColor(0.24f, 0.55f, 0.15f) });
		const FVector Up(0, 0, 180);
		constexpr int32 N = 24;
		for (int32 k = 0; k < N; ++k)
		{
			const double A = 360.0 * k / N, B = 360.0 * (k + 1) / N, M = FMath::DegreesToRadians((A + B) / 2);
			FPart P; P.Act = EAct::Lean; P.Weak = 0.22f; P.Next = { (k + 1) % N, (k + N - 1) % N };
			P.Mid = Up + FVector(FMath::Cos(M) * X, FMath::Sin(M) * X * Flat, 0); P.Face = FMath::RadiansToDegrees(FMath::Atan2(P.Mid.Y, P.Mid.X));
			const int32 S = K.Part(P);
			const FLinearColor Seat = k % 4 < 2 ? FLinearColor(0.48f, 0.03f, 0.02f) : FLinearColor(0.02f, 0.08f, 0.34f);
			auto Row = [&](double Z0, double Z1, double R0, double R1, double I0, double I1, const FLinearColor& C, int32 Skin = Plain) { K.Ring(S, Up, Z0, Z1, R0, R1, I0, I1, 1, Same(C), Skin, EKind::Column, A, B, Flat); };
			Row(0, 700, X, X, X - 90, X - 90, White, Pillars);
			Row(700, 1400, X, X + 60, X - 90, X - 30, White, Pillars);
			Row(0, 90, X - 90, X - 90, 1900, 1900, Stone);
			Row(90, 420, 2450, 2560, 1950, 2420, Seat);       // 前の席
			Row(420, 950, 2900, 3000, 2470, 2860, Seat * 0.8f); // 後ろの席
			Row(1400, 1500, X + 90, X + 90, 2300, 2360, White); // ひさし
			Row(1500, 1560, X + 100, X + 100, X - 60, X - 60, Lamp, Glow);
		}
		for (int32 k = 0; k < 4; ++k)
		{
			FPart P; P.Act = EAct::Topple; P.R = 90; P.Weak = 0.1f; P.On = { k * 6 + 3 };
			P.Mid = Up + FVector((k == 0 || k == 3 ? 1 : -1) * X * 0.80, (k < 2 ? 1 : -1) * X * Flat * 0.80, 0);
			const int32 S = K.Part(P);
			Stack(K, S, P.Mid, 0, 3000, 80, 55, 4, 500, Same(Iron));
			const FVector In = -P.Mid.GetSafeNormal2D(), Side = FVector::UpVector ^ In;
			for (int32 r = 0; r < 2; ++r) { K.Beam(S, P.Mid + FVector(0, 0, 3080 + r * 230) - Side * 420, P.Mid + FVector(0, 0, 3080 + r * 230) + Side * 420, In, 45, 100, 3, Same(FLinearColor(1, 0.95f, 0.82f)), Glow); }
		}
		K.Wide(1750, X, X * Flat); K.Wide(3500, 200, 200);
		break;
	}
	case 4:
	{
		Name = TEXT("まんまるガスタンク"); Words = TEXT("ガスタンクに引火した！");
		Pads.Add(Two);
		const FLinearColor Coat[] = { { 0.58f, 0.07f, 0.05f }, { 0.66f, 0.36f, 0.02f }, { 0.04f, 0.32f, 0.20f }, { 0.03f, 0.15f, 0.52f } };
		for (int32 c = 0; c < 4; ++c)
		{
			const double R = 760;
			FPart P; P.Act = EAct::Burst; P.Weak = 0.10f; P.R = R; P.Mid = FVector(-2430 + c * 1620, 0, 1150);
			if (c > 0) { P.Next.Add(c - 1); }
			if (c < 3) { P.Next.Add(c + 1); }
			const int32 S = K.Part(P);
			K.Ball(S, P.Mid, R, 70, 12, 8, -90, 90, [&](int32 r, int32) { return r == 3 ? White : r == 4 ? Lamp : Coat[c]; }, [](int32 r) { return r == 4 ? Glow : Plain; }, EKind::Column);
			for (int32 k = 0; k < 8; ++k)
			{
				const double A = Tau * (k + 0.5) / 8;
				const FVector D(FMath::Cos(A), FMath::Sin(A), 0);
				K.Beam(S, FVector(P.Mid.X, 0, 15) + D * 720, P.Mid + D * 725, D, 42, 42, 2, Same(White));
			}
		}
		K.Wide(1950, 3150, 740);
		break;
	}
	case 5:
	{
		Name = TEXT("しましま灯台"); Words = TEXT("灯台が倒れる！");
		Pads.Add(One);
		FPart P; P.Act = EAct::Topple; P.R = 620; P.Weak = 0.06f;
		const int32 S = K.Part(P);
		Stack(K, S, FVector::ZeroVector, 0, 8400, 700, 430, 12, 700, [&](int32 k) { return k / 2 % 2 ? White : Red; });
		K.Ring(S, FVector::ZeroVector, 8400, 8520, 680, 680, 0, 0, 12, Same(White));
		K.Ring(S, FVector::ZeroVector, 8520, 8720, 670, 670, 620, 620, 12, Same(Iron));
		K.Ring(S, FVector::ZeroVector, 8520, 9250, 400, 400, 0, 0, 10, Same(FLinearColor(1, 0.86f, 0.50f)), Glow);
		K.Ring(S, FVector::ZeroVector, 9250, 9900, 520, 20, 0, 0, 10, Same(Red));
		FPart Hut; Hut.Weak = 0.35f;
		const int32 U = K.Part(Hut);
		for (int32 s : { -1, 1 }) { K.Box(U, FVector(s * 1050, 0, 300), FVector(320, 420, 298), White, Brick); K.Box(U, FVector(s * 1050, 0, 640), FVector(350, 450, 40), Red); }
		K.Wide(700, 1370, 700); K.Wide(9900, 600, 600);
		break;
	}
	case 6:
	{
		Name = TEXT("光る大輪"); Words = TEXT("大輪が転がり出した！");
		Pads.Add(One);
		const double R = 3050, Tube = 330, Z = R + Tube + 330;
		const FHoop H(Z, HoopYaw);
		FPart L; L.Weak = 0.12f;
		const int32 S = K.Part(L);
		// 輪を左右から抱える台
		for (int32 a = -3; a < 3; ++a) for (int32 s : { -1, 1 })
		{
			const double X0 = a * 330, X1 = X0 + 330;
			auto Lip = [&](double X) { return Z - FMath::Sqrt(FMath::Square(R + Tube) - X * X) + 330; };
			const FVector D = H.Ahead, U = H.Side * s;
			K.Hex(S, { D * X0, D * X1, D * X1 + U * 720, D * X0 + U * 720, D * X0 + FVector(0, 0, Lip(X0) - 330), D * X1 + FVector(0, 0, Lip(X1) - 330), D * X1 + U * 640 + FVector(0, 0, Lip(X1) + 260), D * X0 + U * 640 + FVector(0, 0, Lip(X0) + 260) }, a % 2 ? Iron : Iron * 1.4f);
		}
		FPart W; W.Act = EAct::Roll; W.On = { S }; W.Mid = H.Mid; W.R = R + Tube; W.Weak = 0.3f; W.bWheel = true; W.Face = HoopYaw;
		const int32 Q = K.Part(W);
		constexpr int32 N = 36;
		for (int32 k = 0; k < N; ++k)
		{
			const double A = Tau * k / N, B = Tau * (k + 1) / N;
			const float C = 0.5f + 0.5f * FMath::Cos(A);
			const FLinearColor Neon = FMath::Lerp(FLinearColor(0.75f, 0.01f, 0.10f), FLinearColor(0.80f, 0.22f, 0.01f), C);
			for (int32 s = 0; s < 3; ++s)
			{
				// 光る帯を、黒い枠ではさむ
				const double Y0 = -Tube + s * Tube * 2 / 3, Y1 = Y0 + Tube * 2 / 3, In = s == 1 ? 0.62 : 0.86, Out = s == 1 ? 1 : 0.8;
				K.Hex(Q, { H.At(A, R - Tube * In, Y0), H.At(A, R + Tube * Out, Y0), H.At(A, R + Tube * Out, Y1), H.At(A, R - Tube * In, Y1), H.At(B, R - Tube * In, Y0), H.At(B, R + Tube * Out, Y0), H.At(B, R + Tube * Out, Y1), H.At(B, R - Tube * In, Y1) }, s == 1 ? Iron : Neon, s == 1 ? Plain : Glow);
			}
		}
		K.Wide(700, 1000, 1000); K.Wide(7000, 450, 450);
		break;
	}
	default:
	{
		Name = TEXT("黄金の大聖堂"); Words = TEXT("丸屋根が落ちる！");
		Pads.Add(Two);
		const FLinearColor Gold(0.68f, 0.32f, 0.02f), Cream(0.78f, 0.62f, 0.38f);
		// 柱の輪と、その上の丸屋根
		constexpr int32 N = 14;
		const double Z0 = 1500, Z1 = 4300;
		for (int32 k = 0; k < N; ++k)
		{
			const double A = 360.0 * k / N, B = 360.0 * (k + 1) / N, M = FMath::DegreesToRadians((A + B) / 2);
			FPart P; P.Act = EAct::Lean; P.Weak = 0.2f; P.Next = { (k + 1) % N, (k + N - 1) % N };
			P.Mid = FVector(FMath::Cos(M) * 1000, FMath::Sin(M) * 1000, Z0); P.Face = FMath::RadiansToDegrees(M);
			const int32 S = K.Part(P);
			for (int32 z = 0; z < 4; ++z) { K.Ring(S, FVector::ZeroVector, FMath::Lerp(Z0, Z1, z / 4.0), FMath::Lerp(Z0, Z1, (z + 1) / 4.0), 860, 860, 780, 780, 1, Same(Cream * 0.8f), Pillars, EKind::Column, A, B); }
			for (int32 z = 0; z < 4; ++z) { K.Ring(S, P.Mid - FVector(0, 0, Z0), FMath::Lerp(Z0, Z1, z / 4.0), FMath::Lerp(Z0, Z1, (z + 1) / 4.0), 85, 80, 0, 0, 3, Same(White)); }
		}
		FPart D; D.Act = EAct::Fall; D.Need = 0.5f; D.Weak = 0.35f; D.Mid = FVector(0, 0, Z1); D.R = 1300;
		for (int32 k = 0; k < N; ++k) { D.On.Add(k); }
		const int32 S = K.Part(D);
		K.Ring(S, FVector::ZeroVector, Z1, Z1 + 260, 1150, 1150, 700, 700, N, Same(White));
		K.Ring(S, FVector::ZeroVector, Z1 + 260, Z1 + 330, 1120, 1120, 900, 900, N, Same(Lamp), Glow);
		K.Ball(S, FVector(0, 0, Z1 + 300), 1090, 90, N, 5, 0, 80, [&](int32 r, int32 k) { return k % 2 ? Gold : Gold * 0.82f; }, [](int32) { return Plain; }, EKind::Column);
		K.Ring(S, FVector::ZeroVector, Z1 + 1370, Z1 + 1950, 230, 230, 0, 0, 8, Same(Lamp), Glow);
		K.Ring(S, FVector::ZeroVector, Z1 + 1950, Z1 + 3100, 280, 20, 0, 0, 8, Same(Gold));
		// 左右に広がる土台の建物
		for (int32 s : { -1, 0, 1 })
		{
			FPart P; P.Weak = 0.4f; P.Mid = FVector(s * 2000, 0, 0);
			const int32 H = K.Part(P);
			if (s == 0) { for (int32 k = 0; k < N; ++k) { Parts[k].On.Add(H); } }
			for (int32 z = 0; z < 2; ++z) for (int32 i = 0; i < 4; ++i) for (int32 f : { -1, 1 }) { K.Box(H, FVector(s * 2000 - 750 + i * 500, f * 960, 350 + z * 700), FVector(249, 45, 349), Cream, Pillars); }
			if (s) { for (int32 z = 0; z < 2; ++z) for (int32 j = 0; j < 4; ++j) { K.Box(H, FVector(s * 2960, -690 + j * 460, 350 + z * 700), FVector(45, 229, 349), Cream, Pillars); } }
			for (int32 i = 0; i < 4; ++i) for (int32 j = 0; j < 4; ++j) { K.Box(H, FVector(s * 2000 - 750 + i * 500, -750 + j * 500, 1440), FVector(249, 249, 40), Stone); }
			if (s) { K.Ring(H, FVector(s * 2350, 0, 0), 1480, 1900, 560, 560, 0, 0, 10, Same(White)); K.Ball(H, FVector(s * 2350, 0, 1900), 540, 80, 10, 3, 0, 80, [&](int32, int32 k) { return k % 2 ? Gold : Gold * 0.82f; }, [](int32) { return Plain; }, EKind::Column); }
		}
		K.Wide(1500, 3000, 1000); K.Wide(6000, 1150, 1150);
		break;
	}
	}
	K.Finish();
}

/** 部品ごとに、支えと自分の傷みを見て、崩れるかどうかを決める */
void ATower::StepParts(float Dt)
{
	const TArray<FPart>& Parts = Type->Parts;
	if (Fuse.Num() != Parts.Num()) { Fuse.Init(-1, Parts.Num()); Gone.Init(false, Parts.Num()); }
	TArray<double> Full, Now; Full.Init(0, Parts.Num()); Now.Init(0, Parts.Num());
	for (const FElement& E : Elements) { if (E.Part >= 0) { Full[E.Part] += E.Mass; Now[E.Part] += E.bStanding && !E.bReleased ? E.Mass : 0; } }
	// 倒れた後の根もとが途中で撃ち抜かれたら、その上は宙に残さず落とす
	for (int32 p = 0; p < Parts.Num(); ++p)
	{
		if (!Gone[p] || Now[p] <= 0) { continue; }
		TMap<int32, FVector2D> Slice;
		for (const FElement& E : Elements) { if (E.Part == p) { FVector2D& S = Slice.FindOrAdd(E.Storey, FVector2D::ZeroVector); S.X += E.Mass; S.Y += E.bStanding && !E.bReleased ? E.Mass : 0; } }
		int32 Low = MAX_int32;
		for (const auto& S : Slice) { if (S.Value.Y < S.Value.X * 0.3) { Low = FMath::Min(Low, S.Key); } }
		for (int32 e = 0; e < Elements.Num(); ++e) { const FElement& E = Elements[e]; if (E.Part == p && E.Storey > Low && E.bStanding && !E.bReleased) { Free(e, FMath::VRand() * 200); } }
	}
	TArray<int32> Go;
	for (int32 p = 0; p < Parts.Num(); ++p)
	{
		if (Gone[p]) { continue; }
		const FPart& P = Parts[p];
		int32 Lost = 0;
		for (int32 o : P.On) { Lost += Gone[o]; }
		const bool bLit = Fuse[p] > 0 && (Fuse[p] -= Dt) <= 0;
		if (bLit || Now[p] < Full[p] * (1 - P.Weak) || (P.On.Num() && Lost >= FMath::Max(1.f, P.Need * P.On.Num()))) { Go.Add(p); }
	}
	// 押されただけで傷が浅いときも、必ずどこかから崩れ始める
	if (bShoved && !bFallen && Go.Num() == 0) { Go.Add(0); }
	for (int32 p : Go) { DropPart(p); }
}

void ATower::DropPart(int32 p)
{
	const FPart& P = Type->Parts[p];
	const FVector Base = GetActorLocation();
	Gone[p] = true;
	bFallen = bTouched = bMoving = true;
	++Topples;
	LastBreak = Age;
	for (int32 n : P.Next) { if (!Gone[n] && Fuse[n] <= 0) { Fuse[n] = P.Act == EAct::Burst ? 0.55f : 0.16f; } }
	TArray<int32> List;
	for (int32 e = 0; e < Elements.Num(); ++e) { if (Elements[e].Part == p && Elements[e].bStanding && !Elements[e].bReleased) { List.Add(e); } }
	UE_LOGF(LogTemp, Display, "SMASH part %d act=%d left=%d", p, (int32)P.Act, List.Num());
	if (List.Num() == 0) { return; }
	FVector D = ShotDir.GetSafeNormal2D();
	if (D.IsNearlyZero()) { D = FVector(0, -1, 0); } // 真上から撃たれたら、坂の下へ

	if (P.Act == EAct::Drop || P.Act == EAct::Burst)
	{
		const FVector Mid = P.Act == EAct::Burst ? P.Mid : FVector(P.Mid.X, P.Mid.Y, 0);
		for (int32 e : List)
		{
			const FVector Out = (Elements[e].Center - Mid).GetSafeNormal();
			Free(e, P.Act == EAct::Burst ? Out * FMath::FRandRange(1500.f, 4600.f) + FVector(0, 0, 900) : Out * FMath::FRandRange(80.f, 420.f));
		}
		if (P.Act == EAct::Burst) { Bombs.Add(Base + P.Mid); }
		return;
	}

	double Cut = P.Mid.Z;
	if (P.Act == EAct::Topple)
	{
		// 一番下の、大きく欠けた高さから上が倒れる。欠けていなければ根もとから
		TMap<int32, FVector2D> Slice;
		for (const FElement& E : Elements) { if (E.Part == p) { FVector2D& S = Slice.FindOrAdd(FMath::FloorToInt32(E.Center.Z / 350), FVector2D::ZeroVector); S.X += E.Mass; S.Y += E.bStanding && !E.bReleased ? E.Mass : 0; } }
		int32 Low = MAX_int32;
		for (const auto& S : Slice) { if (S.Value.Y < S.Value.X * 0.65) { Low = FMath::Min(Low, S.Key); } }
		if (Low != MAX_int32) { Cut = (Low + 1) * 350; }
	}
	TArray<int32> Upper;
	for (int32 e : List) { if (P.Act != EAct::Topple || Elements[e].Center.Z > Cut) { Upper.Add(e); } }
	if (Upper.Num() == 0) { return; }
	LastCut = INDEX_NONE;
	LightBreak({}, Upper);
	for (int32 e : Upper) { Elements[e].bStanding = false; }
	if (!Chunks.IsValidIndex(LastCut)) { return; }
	FChunk& C = Chunks[LastCut];
	if (P.Act == EAct::Roll)
	{
		C.Roll = p;
		C.Rest = P.Mid; C.Pos = Base + P.Mid;
		C.Head = P.bWheel ? P.Face : FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X));
		C.Speed = P.bWheel ? 450 : 900;
		if (!P.bWheel)
		{
			// 玉は、傾いていく塔にしばらく乗っている
			for (int32 c = 0; c < Chunks.Num(); ++c) { if (c != LastCut && Chunks[c].bHinge && InChunk.Contains(c)) { C.Ride = c; } }
		}
	}
	else if (P.Act != EAct::Fall)
	{
		// 真っすぐ奥へ倒れると、撃った側からは沈んだように見える。斜め横へ倒して、倒れる姿を見せる
		D = P.Act == EAct::Lean ? FRotator(0, P.Face, 0).Vector() : D.RotateAngleAxis(p % 2 ? -55 : 55, FVector::UpVector);
		C.bHinge = C.bLong = true;
		// 短い塊でも、起き上がらずに必ず倒れる勢いをつける
		const double Rise = FMath::Max(200.0, C.Pos.Z - Base.Z - Cut), Edge = FMath::Min(P.R, Rise * 0.4);
		C.Hinge = Base + FVector(P.Mid.X, P.Mid.Y, Cut) + D * Edge;
		const double Arm = FMath::Square(Rise) + FMath::Square(Edge), Over = FMath::Sqrt(Arm) - Rise;
		C.W = (FVector::UpVector ^ D) * FMath::Max(P.Act == EAct::Lean ? 0.5 : 0.2, FMath::Sqrt(2 * G2 * Tuning.Gravity * Over / (1.33 * Arm)) + 0.12);
	}
}

/** 玉や輪が、坂を下って転がる。立っているビルに当たると押し倒し、少し遅くなる */
void ATower::StepRoll(int32 c, const TArray<int32>& List, double Dt)
{
	const FPart& P = Type->Parts[Chunks[c].Roll];
	const FVector Base = GetActorLocation();
	const double G = G2 * Tuning.Gravity, Now = GetWorld()->GetTimeSeconds();
	auto Place = [this](const FChunk& C, const TArray<int32>& Of, const FVector& O)
	{
		for (int32 e : Of)
		{
			Pose[Elements[e].Bone] = FTransform3f(FQuat4f(C.Rot), FVector3f(C.Pos + C.Rot.RotateVector(Elements[e].Center - C.Rest) - O));
			for (int32 s : Elements[e].Shards) { Pose[s] = FTransform3f(FQuat4f(C.Rot), FVector3f(C.Pos + C.Rot.RotateVector(FVector(Type->RestCS[s].GetTranslation()) - C.Rest) - O)); }
		}
	};
	TArray<int32> Shed;
	{
		FChunk& C = Chunks[c];
		if (C.Ride >= 0)
		{
			const FChunk& R = Chunks[C.Ride];
			const FVector Arm = R.Rot.RotateVector(P.Mid - R.Rest);
			C.Pos = R.Pos + Arm; C.Rot = R.Rot; C.Vel = R.Vel + (R.W ^ Arm);
			if (!R.bHinge || R.Rot.GetUpVector().Z < 0.86) { C.Ride = INDEX_NONE; C.Speed = FMath::Max(900.0, C.Vel.Size2D()); C.Head = FMath::RadiansToDegrees(FMath::Atan2(C.Vel.Y, C.Vel.X)); }
			Place(C, List, Base);
			return;
		}
		C.Age += Dt;
		const bool bSea = C.Pos.Y < City::Quay - 150;
		const double Lay = FMath::Cos(FMath::DegreesToRadians(C.Tilt)); // 横倒しになるほど、中心が低くなる
		const double Ground = bSea ? City::SeaZ + (P.bWheel ? -P.R * 0.25 : P.R * 0.25) * Lay : City::Ground(C.Pos.Y) + FMath::Min(City::Rubble(C.Pos.X, C.Pos.Y), 260.0) + FMath::Max(P.R * Lay, P.bWheel ? 260.0 : P.R);
		FVector Ahead = FRotator(0, C.Head, 0).Vector();
		C.Vel.Z -= G * Dt;
		C.Pos += FVector(Ahead.X * C.Speed, Ahead.Y * C.Speed, C.Vel.Z) * Dt;
		if (C.Pos.Z < Ground)
		{
			if (bSea && !C.bWet) { C.bWet = true; Splashes.Add(FVector(C.Pos.X, C.Pos.Y, City::SeaZ)); }
			if (C.Vel.Z < -700 && !bSea) { Thuds.Add(FVector(C.Pos.X, C.Pos.Y, City::Ground(C.Pos.Y) + 60)); C.Vel.Z *= -0.2; } else { C.Vel.Z = 0; }
			C.Pos.Z = bSea ? FMath::Max(C.Pos.Z, Ground - 120) + (Ground - FMath::Max(C.Pos.Z, Ground - 120)) * FMath::Min(1.0, 5 * Dt) : Ground;
			const double Slope = (City::Ground(C.Pos.Y + 120) - City::Ground(C.Pos.Y - 120)) / 240;
			if (bSea) { C.Speed *= FMath::Exp(-1.1 * Dt); }
			else if (C.Tilt <= 0)
			{
				C.Speed = FMath::Min(3800.0, C.Speed + (650 + G * FMath::Max(0.0, Slope) * 0.5) * Dt);
				// 坂の下（海）へ向かって、少しずつ曲がる
				C.Head += FMath::Clamp(FMath::FindDeltaAngleDegrees(C.Head, -90.0), -1.0, 1.0) * (P.bWheel ? 16 : 45) * Dt;
			}
		}
		// 輪は、遅くなったり長く転がったりすると横倒しになる
		if (P.bWheel && (C.Tilt > 0 || C.Age > 15 || (C.Age > 3 && C.Speed < 700)))
		{
			C.Tilt = FMath::Min(90.0, C.Tilt + (4 + C.Tilt * 1.6) * Dt);
			C.Speed *= FMath::Exp(-0.9 * Dt);
			if (C.Tilt >= 90 && !C.bWet) { Thuds.Add(C.Pos); }
		}
		else if (!P.bWheel && C.Age > 17) { C.Speed *= FMath::Exp(-1.2 * Dt); }
		if (P.bWheel ? C.Tilt >= 90 : C.Age > 3 && C.Speed < 60) { C.bRest = true; UE_LOGF(LogTemp, Display, "SMASH roll end at=(%.0f,%.0f,%.0f) age=%.1f sea=%d", C.Pos.X, C.Pos.Y, C.Pos.Z, C.Age, bSea); }
		if (FMath::Abs(C.Pos.X) > City::Wide + 1500) { C.Head = -90; }
		Ahead = FRotator(0, C.Head, 0).Vector();
		const FVector Axle = FVector::UpVector ^ Ahead;
		const double Turn = C.Speed / P.R * Dt;
		C.Spin += Turn;
		C.Rot = P.bWheel ? (FQuat(Ahead, FMath::DegreesToRadians(C.Tilt)) * FRotator(0, C.Head - P.Face, 0).Quaternion() * FQuat(FVector::UpVector ^ FRotator(0, P.Face, 0).Vector(), C.Spin)).GetNormalized() : (FQuat(Axle, Turn) * C.Rot).GetNormalized();
		C.Vel.X = Ahead.X * C.Speed; C.Vel.Y = Ahead.Y * C.Speed;
		C.W = Axle * C.Speed / P.R;

		// 通ったあとの土煙と、はね飛ばされる車
		if (FMath::FloorToInt32(C.Age / 2) != FMath::FloorToInt32((C.Age - Dt) / 2)) { UE_LOGF(LogTemp, Display, "SMASH roll at=(%.0f,%.0f,%.0f) speed=%.0f left=%d", C.Pos.X, C.Pos.Y, C.Pos.Z, C.Speed, List.Num()); }
		C.Trail += Dt;
		if (C.Trail > 0.1 && !bSea && C.Pos.Z < Ground + 100 && C.Speed > 500) { C.Trail = 0; for (int32 k = 0; k < 6; ++k) { DustAt.Add(FVector(C.Pos.X, C.Pos.Y, City::Ground(C.Pos.Y) + 80) + FMath::VRand() * 200); } }

		// ビルにぶつかる
		TArray<FVector> Probe = { C.Pos };
		if (P.bWheel) { const FVector Flat = Ahead * Lay * P.R; Probe = { C.Pos, C.Pos + Flat * 0.75, C.Pos + Flat * 0.6 - FVector(0, 0, P.R * Lay * 0.6) }; }
		const double Reach = P.bWheel ? P.R * 0.18 : P.R * 0.95;
		for (ATower* T : All)
		{
			if (T == this || C.bRest || Now - T->RolledAt < 0.35 || FVector::DistSquared2D(T->GetActorLocation(), C.Pos) > FMath::Square(P.R + 3500)) { continue; }
			TArray<FBox> Boxes; T->StandBoxes(Boxes, 0);
			for (const FBox& B : Boxes)
			{
				const FVector* Hit = Probe.FindByPredicate([&](const FVector& Q) { return B.ComputeSquaredDistanceToPoint(Q) < Reach * Reach; });
				if (!Hit) { continue; }
				T->RolledAt = Now;
				const FVector At = B.GetClosestPointTo(*Hit);
				const bool bStands = !T->bFallen && !T->bMelt && !T->bShoved;
				if (bStands) { T->GoLight(); T->Knock(At, Ahead); UE_LOGF(LogTemp, Display, "SMASH roll hit at=(%.0f,%.0f) speed=%.0f", At.X, At.Y, C.Speed); }
				else { T->Blast(At, Ahead, 0.5f, 1.2f); }
				C.Speed = FMath::Max(1100.0, C.Speed * (bStands ? 0.88 : 0.95));
				Thuds.Add(At);
				// 当たった所の部材が、いくつか外れる
				for (int32 e : List) { if (bStands && FMath::FRand() < 0.05f && FVector::DistSquared(C.Pos + C.Rot.RotateVector(Elements[e].Center - C.Rest), At) < FMath::Square(P.R)) { Shed.Add(e); } }
				break;
			}
		}
		Place(C, List, Base);
	}
	for (int32 e : Shed) { Free(e, Chunks[c].Vel * 0.5 + FVector(0, 0, 500)); }
	// 半分より多く失うと、形を保てずに崩れる
	int32 Total = 0;
	for (const FElement& E : Type->Elements) { Total += E.Part == Chunks[c].Roll; }
	if (Chunks[c].bRest || List.Num() - Shed.Num() < Total * 0.35) { Chunks[c].Roll = INDEX_NONE; }
}
