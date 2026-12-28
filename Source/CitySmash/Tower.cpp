#include "Tower.h"
#include "Shapes.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Chaos/ErrorReporter.h"
#include "Chaos/PBDRigidClustering.h"
#include "GeometryCollection/Facades/CollectionAnchoringFacade.h"
#include "GeometryCollection/Facades/CollectionConnectionGraphFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionClusteringUtility.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "PBDRigidsSolver.h"
#include "PrimitiveSceneProxy.h"
#include "RenderingThread.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PhysicsProxy/GeometryCollectionPhysicsProxy.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	constexpr float Bay = 500, StoreyH = 350, SlabT = 35, ColW = 60;
	constexpr float PanelBody = 0.45f; // 外壁の板のうち、重さとぶつかる形に数える割合（腰壁の分）

	/** 凸多面体。面ごとに頂点列（外から見て反時計回り）を持つ */
	struct FFace { TArray<FVector> V; FVector N; bool bCut = false; };
	using FSolid = TArray<FFace>;

	FSolid MakeBox(const FVector& H)
	{
		FSolid P;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			for (int32 Sign = -1; Sign <= 1; Sign += 2)
			{
				FVector N = FVector::ZeroVector, U = FVector::ZeroVector;
				N[Axis] = Sign;
				U[(Axis + 1) % 3] = 1;
				const FVector W = FVector::CrossProduct(N, U);
				FFace F; F.N = N;
				for (const FVector2D& C : { FVector2D(-1, -1), FVector2D(1, -1), FVector2D(1, 1), FVector2D(-1, 1) })
				{
					F.V.Add((N + U * C.X + W * C.Y) * H);
				}
				P.Add(F);
			}
		}
		return P;
	}

	/** 平面の裏側（N・x <= D）だけを残す */
	FSolid Clip(const FSolid& In, const FVector& N, double D, bool bCut = true)
	{
		FSolid Out;
		TArray<FVector> Rim;
		for (const FFace& F : In)
		{
			FFace G; G.N = F.N; G.bCut = F.bCut;
			for (int32 i = 0; i < F.V.Num(); ++i)
			{
				const FVector& A = F.V[i];
				const FVector& B = F.V[(i + 1) % F.V.Num()];
				double a = (N | A) - D, b = (N | B) - D;
				if (FMath::Abs(a) < 1e-3) { a = 0; } // ちょうど面の上にある角も、ふたの角に数える
				if (FMath::Abs(b) < 1e-3) { b = 0; }
				if (a <= 0) { G.V.Add(A); }
				if (a == 0) { Rim.Add(A); }
				if ((a < 0 && b > 0) || (a > 0 && b < 0))
				{
					const FVector X = FMath::Lerp(A, B, a / (a - b));
					G.V.Add(X);
					Rim.Add(X);
				}
			}
			if (G.V.Num() >= 3) { Out.Add(G); }
		}
		if (Rim.Num() >= 3)
		{
			FVector C = FVector::ZeroVector;
			for (const FVector& R : Rim) { C += R; }
			C /= Rim.Num();
			const FVector U = (Rim[0] - C).GetSafeNormal(), W = FVector::CrossProduct(N, U);
			Rim.Sort([&](const FVector& A, const FVector& B)
				{ return FMath::Atan2((A - C) | W, (A - C) | U) < FMath::Atan2((B - C) | W, (B - C) | U); });
			FFace Cap; Cap.N = N; Cap.bCut = bCut;
			for (const FVector& R : Rim)
			{
				if (Cap.V.Num() == 0 || FVector::DistSquared(Cap.V.Last(), R) > 0.01) { Cap.V.Add(R); }
			}
			if (Cap.V.Num() >= 3) { Out.Add(Cap); }
		}
		return Out;
	}

	/** 箱を不揃いなかけらに割る */
	TArray<FSolid> Shatter(const FVector& Half, int32 Num, FRandomStream& Rng, const FSolid* Whole = nullptr)
	{
		TArray<FVector> Seeds;
		for (int32 i = 0; i < Num; ++i)
		{
			FVector Best = FVector::ZeroVector; double BestD = -1;
			for (int32 Try = 0; Try < 8; ++Try) // 近すぎる種を避けて、かけらの大きさを揃える
			{
				const FVector S(Rng.FRandRange(-Half.X, Half.X), Rng.FRandRange(-Half.Y, Half.Y), Rng.FRandRange(-Half.Z, Half.Z));
				double DMin = 1e30;
				for (const FVector& O : Seeds) { DMin = FMath::Min(DMin, FVector::DistSquared(S, O)); }
				if (DMin > BestD) { BestD = DMin; Best = S; }
			}
			Seeds.Add(Best);
		}
		TArray<FSolid> Out;
		for (int32 i = 0; i < Num; ++i)
		{
			FSolid P = Whole ? *Whole : MakeBox(Half);
			for (int32 j = 0; j < Num; ++j)
			{
				if (i == j) { continue; }
				const FVector N = (Seeds[j] - Seeds[i]).GetSafeNormal();
				P = Clip(P, N, N | ((Seeds[i] + Seeds[j]) * 0.5));
			}
			if (P.Num() >= 4) { Out.Add(P); }
		}
		return Out;
	}

	FSolid Moved(FSolid P, const FVector& By)
	{
		for (FFace& F : P) { for (FVector& V : F.V) { V += By; } }
		return P;
	}

	/** 部材のもとの形。目玉の建物では、箱から斜めの面を削り出す */
	FSolid MakeWhole(const FElement& E)
	{
		FSolid P = MakeBox(E.Half);
		for (const FVector4& C : E.Cuts)
		{
			// 今の面とほとんど重なる面で削ると、計算の誤差で面が欠けるので飛ばす
			double Far = -1e9;
			for (const FFace& F : P) { for (const FVector& V : F.V) { Far = FMath::Max(Far, FVector(C) | V); } }
			if (Far > C.W + 0.2) { P = Clip(P, FVector(C), C.W, false); }
		}
		return P;
	}

	/** 屋上に載る物を、かけらに分けて作る */
	TArray<FSolid> MakeForm(EForm Form, const FVector& H, FRandomStream& Rng)
	{
		TArray<FSolid> Out;
		if (Form == EForm::Hut) { return Shatter(H, 3, Rng); }
		if (Form == EForm::Tank)
		{
			// 4本の脚と、とがった屋根の木の樽
			const double Leg = H.Z * 0.3, R = H.X * 0.94, Eave = H.Z * 0.5;
			for (int32 a : { -1, 1 }) for (int32 b : { -1, 1 }) { Out.Add(Moved(MakeBox(FVector(H.X * 0.08, H.X * 0.08, Leg)), FVector(a * R * 0.62, b * R * 0.62, Leg - H.Z))); }
			FSolid P = Clip(MakeBox(H), FVector(0, 0, -1), H.Z - 2 * Leg, false);
			for (int32 k = 0; k < 10; ++k)
			{
				const double A = k * PI / 5;
				P = Clip(P, FVector(FMath::Cos(A), FMath::Sin(A), 0), R, false);
				const FVector N = FVector(FMath::Cos(A), FMath::Sin(A), R / (H.Z - Eave)).GetSafeNormal();
				P = Clip(P, N, N.Z * H.Z, false);
			}
			Out.Append(Shatter(H, 3, Rng, &P));
			return Out;
		}
		// 四角すいの屋根と、その上の針
		const double Tip = H.Z * 0.15, Needle = H.X * 0.07;
		FSolid P = MakeBox(H);
		for (int32 k = 0; k < 4; ++k)
		{
			const double A = k * PI / 2;
			const FVector N = FVector(FMath::Cos(A), FMath::Sin(A), H.X / (Tip + H.Z)).GetSafeNormal();
			P = Clip(P, N, N.Z * Tip, false);
		}
		const double Cut = -H.Z * 0.5;
		Out.Add(Clip(P, FVector(0, 0, 1), Cut));
		Out.Add(Clip(P, FVector(0, 0, -1), -Cut));
		Out.Add(Moved(MakeBox(FVector(Needle, Needle, (H.Z - Tip) / 2 + 40)), FVector(0, 0, (H.Z + Tip) / 2 - 40)));
		return Out;
	}
}

void FTuning::Load()
{
	FConfigFile File;
	FString Path = FPaths::ProjectDir() / TEXT("Tuning.ini");
	FParse::Value(FCommandLine::Get(), TEXT("-Tuning="), Path);
	File.Read(Path);
	auto Get = [&](const TCHAR* Key, float& V)
	{
		FString S;
		if (File.GetString(TEXT("Building"), Key, S)) { V = FCString::Atof(*S); }
	};
	float F = Floors;
	Get(TEXT("Floors"), F); Floors = FMath::Clamp(FMath::RoundToInt(F), 3, 40);
	Get(TEXT("BlastRadius"), BlastRadius);
	Get(TEXT("ColumnCapacity"), ColumnCapacity);
	Get(TEXT("FailSpeed"), FailSpeed);
	Get(TEXT("ElementStrength"), ElementStrength);
	Get(TEXT("ShardStrength"), ShardStrength);
	Get(TEXT("BlastSpeed"), BlastSpeed);
	Get(TEXT("MinImpactSpeed"), MinImpactSpeed);
	Get(TEXT("MissileSpeed"), MissileSpeed);
	Get(TEXT("Gravity"), Gravity);
	Get(TEXT("SnapAngle"), SnapAngle);
	Get(TEXT("CrackSpread"), CrackSpread);
	Get(TEXT("HeliSpeed"), HeliSpeed);
	Get(TEXT("HeliClimb"), HeliClimb);
	Get(TEXT("AimSpeed"), AimSpeed);
	Get(TEXT("SlowRate"), SlowRate); SlowRate = FMath::Clamp(SlowRate, 0.02f, 1.f);
	Get(TEXT("Shake"), Shake);
	Get(TEXT("SecondBlast"), SecondBlast);
	Get(TEXT("Dust"), Dust);
	Get(TEXT("LapTime"), LapTime);
	Get(TEXT("Glide"), Glide);
	Get(TEXT("AheadSpeed"), AheadSpeed);
	Get(TEXT("TankSpeed"), TankSpeed);
	Get(TEXT("TankTurn"), TankTurn);
	Get(TEXT("TankBoom"), TankBoom);
	Get(TEXT("EscapeSpeed"), EscapeSpeed);
	Get(TEXT("Volume"), Volume);
	Get(TEXT("AutoSlow"), AutoSlow);
	Get(TEXT("ChainResist"), ChainResist);
	Get(TEXT("Pierce"), Pierce);
	Get(TEXT("HeavyMax"), HeavyMax);
	Get(TEXT("LaserSize"), LaserSize);
	Get(TEXT("LaserSweep"), LaserSweep);
	Get(TEXT("ClusterCount"), ClusterCount); ClusterCount = FMath::Clamp(ClusterCount, 1.f, 40.f);
	Get(TEXT("ClusterWide"), ClusterWide);
	Get(TEXT("ClusterSize"), ClusterSize);
	Get(TEXT("OrbitWide"), OrbitWide);
	Get(TEXT("MeltWide"), MeltWide);
	Get(TEXT("MovingMax"), MovingMax);
}

ATower::ATower()
{
	PrimaryActorTick.bCanEverTick = true;
	Comp = CreateDefaultSubobject<UTowerBody>(TEXT("Tower"));
	Comp->SetMobility(EComponentMobility::Movable);
	RootComponent = Comp;
}

void UTowerType::Make(const FTuning& Tuning, const FDesign& InDesign)
{
	Design = InDesign;
	Floors = Design.Floors; BaysX = Design.BaysX; BaysY = Design.BaysY;
	if (Design.Mark >= 0) { MakeLandmark(); } else { MakeElements(); }
	MakeCollection(Tuning);
}

FIntPoint UTowerType::Inset(int32 S) const
{
	FIntPoint I(0, 0);
	for (const FDesign::FTier& T : Design.Tiers) { if (S >= T.From) { I = FIntPoint(T.InX, T.InY); } }
	return I;
}

void UTowerType::MakeElements()
{
	const float Ox = -Bay * BaysX / 2, Oy = -Bay * BaysY / 2;
	TMap<FIntVector4, int32> Col, Slab;
	auto Add = [&](EKind K, int32 S, const FVector& C, const FVector& H)
	{
		FElement E; E.Kind = K; E.Storey = S; E.Center = C; E.Half = H;
		E.Mass = H.X * H.Y * H.Z * 8e-6f * 2400;
		return Elements.Add(E);
	};
	auto Link = [&](int32 A, int32 B) { Elements[A].Links.AddUnique(B); Elements[B].Links.AddUnique(A); };

	for (int32 S = -1; S < Floors; ++S)
	{
		const float Z0 = S * StoreyH;
		const FIntPoint In = Inset(S);
		const int32 i0 = In.X, i1 = BaysX - In.X, j0 = In.Y, j1 = BaysY - In.Y; // この階が占めるマス
		if (S >= 0)
		{
			for (int32 i = i0; i <= i1; ++i) for (int32 j = j0; j <= j1; ++j)
			{
				const int32 C = Add(EKind::Column, S, FVector(Ox + i * Bay, Oy + j * Bay, Z0 + (StoreyH - SlabT) / 2), FVector(ColW / 2, ColW / 2, (StoreyH - SlabT) / 2));
				Col.Add(FIntVector4(S, i, j, 0), C);
				for (int32 a = i - 1; a <= i; ++a) for (int32 b = j - 1; b <= j; ++b)
				{
					if (const int32* Below = Slab.Find(FIntVector4(S - 1, a, b, 0))) { Link(C, *Below); }
				}
			}
		}
		// 端の床は柱の外面まで広げる。段の上端と1階の上は、さらに張り出す
		const bool bTop = S == Floors - 1 || Inset(S + 1) != In;
		const float Out = ColW / 2 + (S >= 0 && Design.bCornice ? (bTop ? 40 : S == 0 ? 22 : 0) : 0);
		for (int32 i = i0; i < i1; ++i) for (int32 j = j0; j < j1; ++j)
		{
			FVector Lo(Ox + i * Bay, Oy + j * Bay, Z0 + StoreyH - SlabT), Hi(Lo.X + Bay, Lo.Y + Bay, Z0 + StoreyH);
			if (i == i0) { Lo.X -= Out; } if (i == i1 - 1) { Hi.X += Out; }
			if (j == j0) { Lo.Y -= Out; } if (j == j1 - 1) { Hi.Y += Out; }
			const int32 T = Add(S < 0 ? EKind::Foundation : EKind::Slab, S, (Lo + Hi) / 2, (Hi - Lo) / 2);
			Slab.Add(FIntVector4(S, i, j, 0), T);
			if (const int32* L = Slab.Find(FIntVector4(S, i - 1, j, 0))) { Link(T, *L); }
			if (const int32* L = Slab.Find(FIntVector4(S, i, j - 1, 0))) { Link(T, *L); }
			for (int32 a = i; a <= i + 1; ++a) for (int32 b = j; b <= j + 1; ++b)
			{
				if (const int32* C = Col.Find(FIntVector4(S, a, b, 0))) { Link(T, *C); }
			}
		}
		if (S < 0) { continue; }
		for (int32 Side = 0; Side < 4; ++Side) for (int32 k = Side < 2 ? j0 : i0; k < (Side < 2 ? j1 : i1); ++k)
		{
			const bool bX = Side < 2, bFar = Side % 2 == 1; // 面の向き
			const int32 Edge = bX ? (bFar ? i1 : i0) : (bFar ? j1 : j0);
			const float Along = (bX ? Oy : Ox) + (k + 0.5f) * Bay, Fixed = (bX ? Ox : Oy) + Edge * Bay;
			// 腰壁と窓を1枚の板にする。窓の模様は素材が描く
			const float Tall = (StoreyH - SlabT) / 2;
			const FVector C = bX ? FVector(Fixed, Along, Z0 + Tall) : FVector(Along, Fixed, Z0 + Tall);
			const FVector H = bX ? FVector(12, (Bay - ColW) / 2 - 1, Tall - 1) : FVector((Bay - ColW) / 2 - 1, 12, Tall - 1);
			const int32 P = Add(EKind::Panel, S, C, H);
			Elements[P].Mass *= PanelBody; // 窓は軽いので、柱にかかる重さは腰壁の分だけ数える
			const int32 Cell = bFar ? Edge - 1 : Edge, a = bX ? Cell : k, b = bX ? k : Cell;
			Link(P, Slab[FIntVector4(S - 1, a, b, 0)]);
			Link(P, Col[FIntVector4(S, bX ? Edge : k, bX ? k : Edge, 0)]);
			Link(P, Col[FIntVector4(S, bX ? Edge : k + 1, bX ? k + 1 : Edge, 0)]);
		}
	}
	for (const FDesign::FOnRoof& R : Design.Roof)
	{
		const int32 T = Add(EKind::Roof, Floors - 1, FVector(R.At, Floors * StoreyH + R.Half.Z + 1), R.Half);
		Elements[T].Form = R.Form;
		Elements[T].Mass *= 0.2f; // 中は空なので軽い
		for (const auto& It : Slab)
		{
			const FElement& F = Elements[It.Value];
			if (F.Storey == Floors - 1 && FMath::Abs(F.Center.X - R.At.X) < F.Half.X + R.Half.X && FMath::Abs(F.Center.Y - R.At.Y) < F.Half.Y + R.Half.Y) { Link(T, It.Value); }
		}
	}
	Above.Init(0, Floors + 1);
	for (const FElement& E : Elements) { if (E.Kind != EKind::Foundation) { Above[E.Storey] += E.Mass; } }
	for (int32 S = Floors - 1; S >= 0; --S) { Above[S] += Above[S + 1]; }
}

void UTowerType::MakeCollection(const FTuning& Tuning)
{
	FRandomStream Rng(7);
	Collection = NewObject<UGeometryCollection>(this);
	FGeometryCollection& GC = *Collection->GetGeometryCollection();

	struct FShard { int32 Element; FVector Center; FSolid Poly; };
	TArray<FShard> Shards;
	int32 NumV = 0, NumF = 0;
	for (int32 e = 0; e < Elements.Num(); ++e)
	{
		FElement& E = Elements[e];
		const int32 N = E.Kind == EKind::Slab ? (Elements.Num() > 1000 ? 3 : 4) : // 部材の多い高層は、破片が増えすぎて重くならないように粗く割る
			 E.Kind == EKind::Column ? 2 : E.Kind == EKind::Panel ? 2 : 1;
		const FSolid Whole = MakeWhole(E);
		for (FSolid& P : E.Part >= 0 ? Shatter(E.Half, E.Half.GetMin() < 60 && E.Half.GetMax() < 300 ? 1 : 2, Rng, &Whole) : E.Form == EForm::None ? Shatter(E.Half, N, Rng) : MakeForm(E.Form, E.Half, Rng))
		{
			FVector C = FVector::ZeroVector; int32 Num = 0;
			for (const FFace& F : P) { for (const FVector& V : F.V) { C += V; ++Num; } NumV += F.V.Num(); NumF += F.V.Num() - 2; }
			C /= Num;
			E.Shards.Add(1 + Elements.Num() + Shards.Num());
			Shards.Add({ e, C, MoveTemp(P) });
		}
		E.Bone = 1 + e;
	}

	const int32 NumBones = 1 + Elements.Num() + Shards.Num();
	GC.AddElements(NumBones, FGeometryCollection::TransformGroup);
	GC.AddElements(NumV, FGeometryCollection::VerticesGroup);
	GC.AddElements(NumF, FGeometryCollection::FacesGroup);
	GC.AddElements(Shards.Num(), FGeometryCollection::GeometryGroup);
	GC.AddElements(1, FGeometryCollection::MaterialGroup);
	TManagedArray<FVector2f>& UV = *GC.FindUVLayer(0);

	for (int32 b = 0; b < NumBones; ++b)
	{
		GC.Transform[b] = FTransform3f::Identity;
		GC.BoneName[b] = FString::Printf(TEXT("B%d"), b);
		GC.Parent[b] = INDEX_NONE;
		GC.TransformToGeometryIndex[b] = INDEX_NONE;
		GC.SimulationType[b] = FGeometryCollection::FST_Clustered;
		GC.StatusFlags[b] = 0;
	}
	RestCS.Init(FTransform3f::Identity, NumBones);
	auto Attach = [&](int32 Child, int32 Parent, const FVector& Local)
	{
		GC.Transform[Child] = FTransform3f(FVector3f(Local));
		GC.Parent[Child] = Parent;
		GC.Children[Parent].Add(Child);
		RestCS[Child] = FTransform3f(RestCS[Parent].GetTranslation() + FVector3f(Local));
	};
	for (int32 e = 0; e < Elements.Num(); ++e) { Attach(1 + e, 0, Elements[e].Center); }

	int32 v = 0, f = 0;
	FShape Outside;
	for (int32 s = 0; s < Shards.Num(); ++s)
	{
		const FShard& Sh = Shards[s];
		const FElement& E = Elements[Sh.Element];
		const int32 Bone = 1 + Elements.Num() + s;
		Attach(Bone, 1 + Sh.Element, Sh.Center);
		GC.SimulationType[Bone] = FGeometryCollection::FST_Rigid;
		GC.TransformToGeometryIndex[Bone] = s;
		GC.TransformIndex[s] = Bone;
		GC.VertexStart[s] = v; GC.FaceStart[s] = f;

		const float Tint = Rng.FRandRange(-0.02f, 0.02f);
		FRandomStream Room(Sh.Element * 7919); // 同じ板のかけらは同じ窓の模様にする
		const float Rnd = Room.FRand();
		const FVector2D Wide = Half(E.Storey), Next = E.Storey + 1 < Floors ? Half(E.Storey + 1) : FVector2D::ZeroVector;
		const bool bEdge = FMath::Abs(E.Center.X) + E.Half.X > Wide.X - 1 || FMath::Abs(E.Center.Y) + E.Half.Y > Wide.Y - 1;
		const bool bRoof = FMath::Abs(E.Center.X) > Next.X || FMath::Abs(E.Center.Y) > Next.Y || E.Storey == Floors - 1; // 上に階がない床
		const FLinearColor Wall = Design.Wall;
		const FSolid Whole = E.Part >= 0 ? MakeWhole(E) : FSolid();
		// 面の色：外に見える所は外壁の色、床は部屋ごとに違う色、天井と中の柱は白っぽく
		auto Paint = [&](const FVector& N) -> FLinearColor
		{
			const FLinearColor Shade(Tint, Tint, Tint, 0);
			if (E.Part >= 0) { return E.Color + Shade; }
			if (E.Form == EForm::Tank) { return Sh.Center.Z < -E.Half.Z * 0.5 ? FLinearColor(0.10f, 0.10f, 0.11f) : N.Z > 0.3 ? FLinearColor(0.20f, 0.19f, 0.18f) + Shade : FLinearColor(0.33f, 0.18f, 0.09f) + Shade * 2; }
			if (E.Form == EForm::Spire) { return FLinearColor(0.05f, 0.19f, 0.14f) + Shade * 0.5f; } // 緑青の銅
			if (E.Form == EForm::Hut) { return N.Z > 0.5 ? FLinearColor(0.40f, 0.39f, 0.37f) + Shade : Wall * 0.85f + Shade; }
			if (E.Kind == EKind::Panel) { return Wall + Shade; }
			if (E.Kind == EKind::Column) { return bEdge ? Wall * 1.12f + Shade : FLinearColor(0.60f, 0.58f, 0.54f) + Shade; }
			if (E.Kind == EKind::Foundation) { return FLinearColor(0.30f, 0.30f, 0.30f); }
			if (N.Z < -0.5) { return FLinearColor(0.62f, 0.61f, 0.58f) + Shade; }
			if (N.Z < 0.5) { return Wall * 1.12f + Shade; }
			if (bRoof) { return FLinearColor(0.42f, 0.41f, 0.39f) + Shade; }
			static const FLinearColor Floor[] = { FLinearColor(0.42f, 0.27f, 0.15f), FLinearColor(0.20f, 0.30f, 0.36f), FLinearColor(0.46f, 0.40f, 0.30f), FLinearColor(0.40f, 0.16f, 0.12f) };
			return Floor[E.Storey % 4] + Shade;
		};
		FBox Bounds(ForceInit);
		float R0 = 1e9f, R1 = 0;
		for (const FFace& Face : Sh.Poly)
		{
			const FVector3f N(Face.N);
			const FVector3f T = FVector3f((Face.V[1] - Face.V[0]).GetSafeNormal());
			const int32 First = v;
			FLinearColor Color = Face.bCut ? FLinearColor(0.70f, 0.62f, 0.50f) : Paint(Face.N); // 断面は外壁より明るい生のコンクリート
			Color.A = Rnd;
			const FVector3f B = FVector3f::CrossProduct(N, T);
			const bool bWindow = E.Kind == EKind::Panel && !Face.bCut && FMath::Abs(E.Half.X > E.Half.Y ? Face.N.Y : Face.N.X) > 0.5;
			// 素材への合図：窓のある面は「模様の番号×2＋0〜1」、ほかの面は-4、断面は30前後のメートル
			FVector SideU, SideV; FBox2D Span(ForceInit);
			const bool bSkin = E.Part >= 0 && E.Skin >= 0 && !Face.bCut && (E.Skin == 5 || FMath::Abs(Face.N.Z) < 0.95);
			if (bSkin)
			{
				// 割れたかけらでも、もとの面の上の同じ場所の模様にする
				SideU = (FVector::UpVector ^ Face.N).GetSafeNormal(); if (SideU.IsNearlyZero()) { SideU = FVector::ForwardVector; }
				SideV = Face.N ^ SideU;
				for (const FFace& W : Whole) { if ((W.N | Face.N) > 0.999) { for (const FVector& Q : W.V) { Span += FVector2D(Q | SideU, Q | SideV); } } }
			}
			auto PaintUV = [&](const FVector& P)
			{
				if (bSkin)
				{
					const FVector2D Size = Span.GetSize(), At = (FVector2D(P | SideU, P | SideV) - Span.Min) / FVector2D(FMath::Max(1.0, Size.X), FMath::Max(1.0, Size.Y));
					return FVector2f(E.Skin * 2 + FMath::Clamp(At.X, 0.0, 0.999), FMath::Clamp(At.Y, 0.0, 1.0));
				}
				if (bWindow) { return FVector2f((E.Storey == 0 ? 4 : Design.Style) * 2 + ((E.Half.X > E.Half.Y ? P.X / E.Half.X : P.Y / E.Half.Y) + 1) / 2, (P.Z / E.Half.Z + 1) / 2); }
				if (Face.bCut) { return FVector2f(30 + (FVector3f(P) | T) / 100, 30 + (FVector3f(P) | B) / 100); }
				return FVector2f(-4, -4);
			};
			// 外から見える面だけを、壊れる前の形に写す
			const bool bOut = (Face.N.X * E.Center.X > 0 && FMath::Abs(E.Center.X) > Wide.X - 45) || (Face.N.Y * E.Center.Y > 0 && FMath::Abs(E.Center.Y) > Wide.Y - 45);
			const bool bSeen = E.Part >= 0 || E.Kind == EKind::Roof ? true : E.Kind == EKind::Foundation ? false : E.Kind == EKind::Panel ? bWindow && bOut : E.Kind == EKind::Column ? bEdge && FMath::Abs(Face.N.Z) < 0.5 : bEdge || (bRoof && Face.N.Z > 0.5);
			if (bSeen && !Face.bCut)
			{
				TArray<FVector> Ps; TArray<FVector2f> Uvs;
				for (const FVector& P : Face.V) { Ps.Add(E.Center + P); Uvs.Add(PaintUV(P)); }
				Outside.Face(Ps, Face.N, Uvs, Color);
			}
			for (const FVector& P : Face.V)
			{
				const FVector L = P - Sh.Center;
				GC.Vertex[v] = FVector3f(L); GC.Normal[v] = N; GC.TangentU[v] = T; GC.TangentV[v] = B;
				UV[v] = PaintUV(P);
				GC.Color[v] = Color;
				GC.BoneMap[v] = Bone;
				Bounds += L; R1 = FMath::Max(R1, (float)L.Size());
				++v;
			}
			R0 = FMath::Min(R0, (float)FMath::Abs((Face.V[0] - Sh.Center) | Face.N));
			for (int32 k = 1; k + 1 < Face.V.Num(); ++k, ++f)
			{
				// 表裏は左手系に合わせる
				GC.Indices[f] = FIntVector(First, First + k + 1, First + k);
				GC.Visible[f] = true; GC.Internal[f] = false; GC.MaterialID[f] = 0; GC.MaterialIndex[f] = f;
			}
		}
		GC.VertexCount[s] = v - GC.VertexStart[s]; GC.FaceCount[s] = f - GC.FaceStart[s];
		GC.BoundingBox[s] = Bounds; GC.InnerRadius[s] = R0; GC.OuterRadius[s] = R1;
	}
	Shell = Outside.Make(this, TEXT("/Game/M_Building.M_Building"));
	GC.Sections[0].MaterialID = 0; GC.Sections[0].FirstIndex = 0; GC.Sections[0].NumTriangles = NumF;
	GC.Sections[0].MinVertexIndex = 0; GC.Sections[0].MaxVertexIndex = NumV - 1;
	FGeometryCollectionClusteringUtility::UpdateHierarchyLevelOfChildren(&GC, INDEX_NONE);

	Chaos::Facades::FCollectionAnchoringFacade Anchor(GC);
	Anchor.AddAnchoredAttribute();
	for (const FElement& E : Elements)
	{
		if (E.Kind == EKind::Foundation) { Anchor.SetAnchored(E.Bone, true); }
	}

	Collection->Materials = { LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/M_Building.M_Building")) };
	Collection->DamageThreshold = { Tuning.ElementStrength, Tuning.ShardStrength }; // 先頭は「全体から部材が外れる」強さ
	// 有効にすると、衝撃は最寄りの部材1つだけに入り、そこから隣へ弱まりながら伝わる。
	// 無効だと全部材に同じ衝撃が入り、一度に粉々になる（UE 5.9で確認）
	Collection->DamagePropagationData.bEnabled = true;
	Collection->DamagePropagationData.BreakDamagePropagationFactor = Tuning.CrackSpread;
	Collection->DamagePropagationData.ShockDamagePropagationFactor = 0;
	Collection->bRemoveOnMaxSleep = false;
	Collection->bMassAsDensity = true;
	Collection->Mass = 2400;
	Collection->EnableNanite = false;
	Collection->bUseFullPrecisionUVs = true; // 断面の模様の座標が粗くならないように
	Collection->bSupportRayTracing = false;
	FGeometryCollectionCollisionTypeData& Shape = Collection->GetDefaultSizeSpecificData().CollisionShapes[0];
	Shape.CollisionType = ECollisionTypeEnum::Chaos_Volumetric;
	Shape.ImplicitType = EImplicitTypeEnum::Chaos_Implicit_Convex;
	Shape.CollisionMarginFraction = 0.01f;

	// 外壁の板は窓まで1枚なので、ぶつかる形だけ腰壁ほどに縮めておく（そのままだと接触が増えて重い）
	const TArray<FVector3f> Look(&GC.Vertex[0], NumV);
	for (int32 s = 0; s < Shards.Num(); ++s)
	{
		if (Elements[Shards[s].Element].Kind != EKind::Panel) { continue; }
		for (int32 k = 0; k < GC.VertexCount[s]; ++k) { GC.Vertex[GC.VertexStart[s] + k].Z *= PanelBody; }
	}
	Collection->UpdateConvexGeometry();
	Collection->InvalidateCollection();
	FSharedSimulationParameters Params;
	Collection->GetSharedSimulationParams(Params);
	Params.MaximumMassClamp = 1e6f;
	Chaos::FErrorReporter Errors;
	BuildSimulationData(Errors, GC, Params);
	Collection->CacheMaterialDensity();
	for (int32 k = 0; k < NumV; ++k) { GC.Vertex[k] = Look[k]; } // 描く形は元の大きさに戻す
#if WITH_EDITOR
	Collection->RebuildRenderData();
#endif
	if (FParse::Param(FCommandLine::Get(), TEXT("OldGraph"))) { return; }
	// どの部材どうしがつながっているかを、自動推定に任せず明示する。途中の処理で消されるので、必ず最後に入れる
	GeometryCollection::Facades::FCollectionConnectionGraphFacade Graph(*Collection->GetGeometryCollection());
	Graph.DefineSchema();
	for (const FElement& E : Elements)
	{
		for (int32 L : E.Links) { if (Elements[L].Bone > E.Bone) { Graph.Connect(E.Bone, Elements[L].Bone); } }
		for (int32 a = 0; a < E.Shards.Num(); ++a) for (int32 b = a + 1; b < E.Shards.Num(); ++b) { Graph.Connect(E.Shards[a], E.Shards[b]); }
	}
}

void ATower::Build(UTowerType* InType, const FTuning& InTuning)
{
	Type = InType;
	Elements = Type->Elements;
	Tuning = InTuning;
	if (IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(TEXT("p.chaos.MinContactSpeedForStrainEval"))) { V->Set(Tuning.MinImpactSpeed); }
	AWorldSettings* WS = GetWorld()->GetWorldSettings();
	WS->bGlobalGravitySet = true;
	WS->GlobalGravityZ = -980.f * Tuning.Gravity;
	Comp->SetCollisionProfileName(TEXT("BlockAll"));
#if WITH_EDITOR
	Type->Collection->CreateSimulationDataIfNeeded(); // 型ごとに1回だけ。遊んでいる最中に走ると、最初の1発で0.1秒引っかかる
#endif
	Comp->SetRestCollection(Type->Collection, true);
	Dice.Initialize(FMath::Rand());
	Comp->MarkRenderStateDirty();
}

void ATower::HideBehind(UInstancedStaticMeshComponent* InShell, int32 InIndex)
{
	Shell = InShell; ShellIndex = HomeIndex = InIndex;
	Comp->SetVisibility(false);
}

void ATower::Paint(int32 Shade) { Comp->SetCustomPrimitiveDataFloat(6, Shade); }

void ATower::SetLit(float InLit) { Lit = InLit; Comp->SetCustomPrimitiveDataFloat(7, Lit); }

void ATower::Warm(bool bOn) { if (ShellIndex != INDEX_NONE) { Comp->SetVisibility(bOn); } }

void ATower::Reveal()
{
	if (ShellIndex == INDEX_NONE) { return; }
	Comp->SetVisibility(true);
	// 描画が追いつくまで重ねておくと二重に見えるので、同じコマで入れ替える
	if (Shell.IsValid()) { Shell->UpdateInstanceTransform(ShellIndex, FTransform(FQuat::Identity, GetActorLocation(), FVector::ZeroVector), true, true, true); }
	ShellIndex = INDEX_NONE; bShellOn = false;
}

void ATower::ShowShell(bool bOn)
{
	if (bOn == bShellOn || !Shell.IsValid() || HomeIndex == INDEX_NONE) { return; }
	bShellOn = bOn;
	Shell->UpdateInstanceTransform(HomeIndex, FTransform(FQuat::Identity, GetActorLocation(), bOn ? FVector::OneVector : FVector::ZeroVector), true, true, true);
}

void ATower::Conceal(bool bOn)
{
	SetActorHiddenInGame(bOn);
	if (!bOn && IsReal()) { ShowShell(false); }
}

void ATower::BeGhost()
{
	SetActorTickEnabled(false);
	Comp->DestroyPhysicsState();
	if (FGeometryDynamicCollection* DC = Comp->GetDynamicCollection()) { for (int32 b = 0; b < Type->RestCS.Num(); ++b) { DC->SetHasParent(b, false); } }
	SetActorHiddenInGame(true);
}

void ATower::SetGhostPose(TArray<FTransform>&& P)
{
	FBox B(ForceInit);
	for (const FTransform& X : P) { if (X.GetTranslation().Z > -9e5) { B += X.GetTranslation(); } }
	Comp->SetPose(MoveTemp(P), B.ExpandBy(400));
}

namespace
{
	// エンジンが外へ出していない RootSpaceBounds に触れるための、決まった書き方
	template <typename Tag, typename Tag::Type M> struct TOpen { friend typename Tag::Type Get(Tag) { return M; } };
	struct FRootBounds { typedef FBox UGeometryCollectionComponent::*Type; friend Type Get(FRootBounds); };
	template struct TOpen<FRootBounds, &UGeometryCollectionComponent::RootSpaceBounds>;
}

void UTowerBody::SetPose(TArray<FTransform>&& P, const FBox& Box)
{
	// 根もとの部品は動かないので、入れた外枠がそのまま使われる
	if (Box.IsValid) { this->*Get(FRootBounds()) = Box; }
	Calm(false);
	SetRestState(MoveTemp(P));
}

namespace
{
	struct FProxyFlag : FPrimitiveSceneProxy
	{
		static void Set(FPrimitiveSceneProxy* P, bool bOn) { static_cast<FProxyFlag*>(P)->bAlwaysHasVelocity = bOn; }
	};
}

void UTowerBody::Calm(bool bOn)
{
	FPrimitiveSceneProxy* P = SceneProxy;
	if (bOn ? P == Calmed : !Calmed) { return; }
	Calmed = bOn ? P : nullptr;
	if (P) { ENQUEUE_RENDER_COMMAND(TowerCalm)([P, bOn](FRHICommandListBase&) { FProxyFlag::Set(P, !bOn); }); }
}

TArray<TWeakObjectPtr<ATower>> ATower::Soon;

void ATower::Solidify()
{
	if (bLight || Comp->bSolid) { return; }
	const double T0 = FPlatformTime::Seconds();
	Comp->bSolid = true;
	Comp->RecreatePhysicsState();
	SolidAt = GFrameCounter;
	WakeTimer = 0;
	UE_LOGF(LogTemp, Display, "SMASH solid %.1fms", (FPlatformTime::Seconds() - T0) * 1000);
}

/** 細かく崩れるビルの破片が当たる、まわりのビルにも用意する（近い順に1コマ1棟） */
void ATower::SolidifyAround()
{
	if (Age - AroundAge < 3) { return; }
	AroundAge = Age;
	TArray<ATower*> Near;
	for (ATower* T : All) { if (T != this && !T->bLight && FVector::DistSquared2D(T->GetActorLocation(), GetActorLocation()) < FMath::Square(9000.0)) { Near.Add(T); T->WakeTimer = 0; } }
	Near.Sort([this](const ATower& A, const ATower& B) { return FVector::DistSquared2D(A.GetActorLocation(), GetActorLocation()) < FVector::DistSquared2D(B.GetActorLocation(), GetActorLocation()); });
	for (ATower* T : Near) { if (!T->Comp->bSolid) { Soon.AddUnique(T); } }
}

void ATower::GetLook(float (&Look)[8]) const
{
	const TArray<float>& D = Comp->GetCustomPrimitiveData().Data;
	for (int32 k = 0; k < 8; ++k) { Look[k] = D.IsValidIndex(k) ? D[k] : 0; }
}

void ATower::SetLook(const float (&Look)[8])
{
	float Now[8]; GetLook(Now);
	for (int32 k = 0; k < 8; ++k) { if (Now[k] != Look[k]) { Comp->SetCustomPrimitiveDataFloat(k, Look[k]); } }
}

/** 部材や破片の、いま実際に動いている一番上の塊 */
template <typename T> static T* TopOf(T* P)
{
	while (P && P->Parent()) { P = P->Parent(); }
	return P;
}

void ATower::WakeSoon(const TArray<int32>& Upper, const FVector2D& Tip)
{
	if (bLight) { return; }
	TArray<int32> Bones;
	for (int32 e : Upper) { Bones.Add(Elements[e].Bone); }
	for (int32 Delay : { 3, 12 })
	{
		const FVector Lean = Delay == 3 ? FVector(Tip, 0) : FVector::ZeroVector; // 倒れる向きへ、最初だけ軽く勢いをつける
		Pending.Add({ Delay, [this, Bones, Lean]()
		{
			FGeometryCollectionPhysicsProxy* Proxy = Comp->GetPhysicsProxy();
			Chaos::FPhysicsSolver* Solver = GetWorld()->GetPhysicsScene()->GetSolver();
			if (!Proxy || !Solver) { return; }
			Solver->EnqueueCommandImmediate([Solver, Proxy, Bones, Lean]()
			{
				TSet<const void*> Done;
				for (int32 b : Bones)
				{
					auto* P = TopOf(Proxy->GetParticle_Internal(b));
					if (P && !P->Disabled() && P->ObjectState() == Chaos::EObjectStateType::Sleeping)
					{
						Solver->GetEvolution()->SetParticleObjectState(P, Chaos::EObjectStateType::Dynamic);
						Solver->GetEvolution()->WakeParticle(P);
					}
					bool bDone = false; Done.Add(P, &bDone);
					if (!P || bDone || Lean.IsZero() || P->ObjectState() != Chaos::EObjectStateType::Dynamic || P == Proxy->GetParticle_Internal(b)) { continue; }
					P->SetW(P->GetW() + FVector::CrossProduct(FVector::UpVector, Lean) * 0.22);
					P->SetV(P->GetV() + Lean * 330);
				}
			});
		} });
	}
}

void ATower::Break(const TArray<int32>& Release, const TArray<int32>& Upper)
{
	Reveal();
	if (bLight) { LightBreak(Release, Upper); return; }
	FGeometryCollectionPhysicsProxy* Proxy = Comp->GetPhysicsProxy();
	FPhysScene_Chaos* Scene = GetWorld()->GetPhysicsScene();
	if (!Proxy || !Scene || Release.Num() == 0) { return; }
	TArray<int32> Bones, UpperBones;
	for (int32 e : Release) { Bones.Add(Elements[e].Bone); Broke(Elements[e], Poses()[Elements[e].Bone].GetTranslation()); Elements[e].bReleased = true; Elements[e].bStanding = false; }
	for (int32 e : Upper) { UpperBones.Add(Elements[e].Bone); }
	Chaos::FPhysicsSolver* Solver = Scene->GetSolver();
	Solver->EnqueueCommandImmediate([Solver, Proxy, Bones, UpperBones]()
	{
		// 塊が組み直されるたびにエンジンが近い部材どうしを自動でつなぐので、上と下をまたぐ継ぎ目は種類を問わず全部切る
		TSet<const void*> Set;
		for (int32 b : UpperBones) { Set.Add(Proxy->GetParticle_Internal(b)); }
		for (int32 b : UpperBones)
		{
			auto* A = Proxy->GetParticle_Internal(b);
			if (!A) { continue; }
			A->ConnectivityEdges().RemoveAll([&](const auto& Edge)
			{
				if (!Edge.Sibling || Set.Contains(Edge.Sibling->CastToClustered())) { return false; }
				if (auto* B = Edge.Sibling->CastToClustered()) { B->ConnectivityEdges().RemoveAll([A](const auto& Back) { return Back.Sibling == A; }); }
				return true;
			});
		}
		Chaos::FRigidClustering& RC = Solver->GetEvolution()->GetRigidClustering();
		for (int32 b : Bones)
		{
			if (auto* P = Proxy->GetParticle_Internal(b)) { if (P->Parent()) { RC.SetExternalStrain(P, P->GetInternalStrains()); } }
		}
	});
	bTouched = true;
	LastBreak = Age;
}

double ATower::Depth(const FVector& Dir, double Z) const
{
	if (Type->IsMark()) { return 1000; }
	const FVector2D H = Type->HalfAt(Z - GetActorLocation().Z);
	return FMath::Min(2 * H.X / FMath::Max(0.01, FMath::Abs(Dir.X)), 2 * H.Y / FMath::Max(0.01, FMath::Abs(Dir.Y)));
}

bool ATower::InReach(const FVector& Center) const { return Comp->Bounds.GetBox().ComputeSquaredDistanceToPoint(Center) <= FMath::Square(Tuning.BlastRadius * 1.2f); }

void ATower::Blast(const FVector& Center, const FVector& Dir, float PushScale, float Size, float Length)
{
	if (bMelt || (Length <= 0 && !InReach(Center))) { return; }
	if (Type->IsMark()) { GoLight(); ShotDir = Dir; }
	if (!bLight)
	{
		// 物理の用意には数コマかかるので、少し待ってから壊す
		Solidify(); SolidifyAround();
		if (GFrameCounter - SolidAt < 3) { Late.Add({ 3, [this, Center, Dir, PushScale, Size, Length]() { Blast(Center, Dir, PushScale, Size, Length); } }); return; }
	}
	ReadState();
	const TArray<FTransform3f>& CS = Poses();
	FRandomStream Rng(FMath::Rand());
	TArray<int32> Hit, Shatter, Push;
	const bool bJam = NumMoving() > 1000; // すでに破片だらけなら、外して飛ばすだけにして、細かくは砕かない（重くなりすぎるため）
	for (int32 e = 0; e < Elements.Num(); ++e)
	{
		const FElement& E = Elements[e];
		if (E.Kind == EKind::Foundation) { continue; }
		const FTransform3f& T = CS[E.Bone];
		const FVector Near = Length > 0 ? OnLine(Center, Dir, Length, GetActorLocation() + FVector(T.GetTranslation())) : Center;
		const FVector L(T.InverseTransformPosition(FVector3f(Near - GetActorLocation())));
		const float D = FMath::Sqrt(FBox(-E.Half, E.Half).ComputeSquaredDistanceToPoint(L)); // 部材の表面までの距離
		const float R = Tuning.BlastRadius * Size * Rng.FRandRange(0.8f, 1.1f);
		if (D < R)
		{
			Push.Add(e);
			if (!E.bReleased) { Hit.Add(e); }
			if (D < R * 0.75f && !bJam) { Shatter.Add(e); }
		}
	}
	Break(Hit, {});
	UE_LOGF(LogTemp, Display, "SMASH blast z=%.0f hit=%d push=%d", Center.Z, Hit.Num(), Push.Num());
	if (bLight) { PushBits(Center, Dir, Tuning.BlastRadius * Size, Tuning.BlastSpeed * PushScale, Length); return; }

	// 部材を外した次の瞬間に、近いものを砕き、外へ飛ばす
	TArray<int32> ShatterBones, PushBones;
	for (int32 e : Shatter) { ShatterBones.Append(Elements[e].Shards); }
	for (int32 e : Push) { PushBones.Add(Elements[e].Bone); PushBones.Append(Elements[e].Shards); }
	auto OnPhysics = [this](TFunction<void(Chaos::FPhysicsSolver*, FGeometryCollectionPhysicsProxy*)> Fn)
	{
		FGeometryCollectionPhysicsProxy* Proxy = Comp->GetPhysicsProxy();
		Chaos::FPhysicsSolver* Solver = GetWorld()->GetPhysicsScene()->GetSolver();
		if (Proxy && Solver) { Solver->EnqueueCommandImmediate([=]() { Fn(Solver, Proxy); }); }
	};
	Pending.Add({ 2, [OnPhysics, ShatterBones]()
	{
		OnPhysics([ShatterBones](Chaos::FPhysicsSolver* Solver, FGeometryCollectionPhysicsProxy* Proxy)
		{
			for (int32 b : ShatterBones)
			{
				auto* P = Proxy->GetParticle_Internal(b);
				if (P && P->Parent() && !P->Parent()->Disabled()) { Solver->GetEvolution()->GetRigidClustering().SetExternalStrain(P, P->GetInternalStrains()); }
			}
		});
	} });
	const float Speed = Tuning.BlastSpeed * PushScale, Radius = Tuning.BlastRadius * Size;
	Pending.Add({ 4, [OnPhysics, PushBones, Center, Dir, Speed, Radius, Length]()
	{
		OnPhysics([PushBones, Center, Dir, Speed, Radius, Length](Chaos::FPhysicsSolver* Solver, FGeometryCollectionPhysicsProxy* Proxy)
		{
			for (int32 b : PushBones)
			{
				auto* P = Proxy->GetParticle_Internal(b);
				if (!P || P->Disabled() || P->Parent() || P->ObjectState() == Chaos::EObjectStateType::Kinematic) { continue; }
				const FVector D = P->GetX() - OnLine(Center, Dir, Length, P->GetX());
				const float Fall = FMath::Clamp(1.2f - D.Size() / (Radius * 1.6f), 0.15f, 1.f);
				// 外へ押し出しつつ、少し上と、着弾してきた側へ吹き返す
				const FVector V = (D.GetSafeNormal() + FVector(0, 0, 0.35f) + Dir * Blow(Length)) * Speed * Fall * FMath::FRandRange(0.5f, 1.2f);
				P->SetV(P->GetV() + V);
				P->SetW(FMath::VRand() * FMath::FRandRange(0.5f, 4.f));
				Solver->GetEvolution()->WakeParticle(P);
			}
		});
	} });
}

const TArray<FTransform3f>& ATower::Poses() const { return bLight ? Pose : Comp->GetComponentSpaceTransforms3f(); }

void ATower::ReadState()
{
	if (bLight) { return; }
	const FGeometryDynamicCollection* DC = Comp->GetDynamicCollection();
	if (!DC) { return; }
	const TArray<FTransform3f>& CS = Poses();
	for (FElement& E : Elements)
	{
		if (E.Kind == EKind::Foundation) { continue; }
		// 一度崩れ始めると残りは「内部のかたまり」に組み直される。その親が動かない種類なら、まだ地面とつながっている
		const Chaos::EInternalClusterType Group = (Chaos::EInternalClusterType)DC->GetInternalClusterParentTypeAttribute()[E.Bone];
		if (!DC->GetHasParent(E.Bone) && Group == Chaos::EInternalClusterType::None && !E.bReleased) { E.bReleased = true; Broke(E, FVector3f(CS[E.Bone].GetTranslation())); }
		if (Group == Chaos::EInternalClusterType::Dynamic) { E.bStanding = false; }
		if (E.bStanding && (E.bReleased || FVector3f::DistSquared(CS[E.Bone].GetTranslation(), Type->RestCS[E.Bone].GetTranslation()) > 100)) { E.bStanding = false; }
	}
}

void ATower::Solve(float Dt)
{
	ReadState();
	// 階ごとに、その上の重さと重心を、残った柱でどう分け合うかを求める（平らな床を柱が支える近似）
	const int32 N = Type->Floors;
	TArray<double> W; TArray<FVector2D> M; TArray<TArray<int32>> Cols;
	W.Init(0, N + 1); M.Init(FVector2D::ZeroVector, N + 1); Cols.SetNum(N);
	for (int32 e = 0; e < Elements.Num(); ++e)
	{
		const FElement& E = Elements[e];
		if (E.Kind == EKind::Foundation) { continue; }
		if (!E.bStanding) { continue; }
		// 柱と壁はその階の柱より下、床と屋上の物はその階の柱が支える
		const int32 K = E.Kind == EKind::Slab || E.Kind == EKind::Roof ? E.Storey : E.Storey - 1;
		if (K >= 0) { W[K] += E.Mass; M[K] += FVector2D(E.Center) * E.Mass; }
		if (E.Kind == EKind::Column) { Cols[E.Storey].Add(e); }
	}
	for (int32 S = N - 2; S >= 0; --S) { W[S] += W[S + 1]; M[S] += M[S + 1]; }

	for (int32 S = 0; S < N; ++S)
	{
		if (W[S] <= 0) { break; }
		const int32 n = Cols[S].Num(), NumCols = Type->NumColumns(S);
		if (n == NumCols) { continue; }
		const FVector2D Com = M[S] / W[S];
		FVector2D C = FVector2D::ZeroVector;
		for (int32 e : Cols[S]) { C += FVector2D(Elements[e].Center); }
		if (n) { C /= n; }
		double Ixx = 1e4, Iyy = 1e4, Ixy = 0;
		for (int32 e : Cols[S]) { const FVector2D R = FVector2D(Elements[e].Center) - C; Ixx += R.X * R.X; Iyy += R.Y * R.Y; Ixy += R.X * R.Y; }
		const double Det = Ixx * Iyy - Ixy * Ixy;
		const FVector2D O = Com - C;
		const FVector2D G((Iyy * O.X - Ixy * O.Y) / Det, (Ixx * O.Y - Ixy * O.X) / Det);
		// 重心が残った柱の範囲の外に出たか：重心の方向に、重心より先の柱が1本もない
		const FVector2D Od = O.GetSafeNormal();
		double Reach = -1e9;
		for (int32 e : Cols[S]) { Reach = FMath::Max(Reach, (FVector2D(Elements[e].Center) - C) | Od); }
		const bool bTopple = n == 0 || (O.Size() > 1 && O.Size() > Reach + 30);
		const double Design = Type->Above[S] / NumCols;

		TArray<int32> Fail;
		if (!bTopple)
		{
			for (int32 e : Cols[S])
			{
				const FVector2D R = FVector2D(Elements[e].Center) - C;
				const double Ratio = W[S] * (1.0 / n + (R | G)) / Design;
				if (Ratio > Tuning.ColumnCapacity)
				{
					bStrain = true;
					Elements[e].Damage += (Ratio - Tuning.ColumnCapacity) * Tuning.FailSpeed * Dt;
					if (Elements[e].Damage > 1) { Fail.Add(e); }
				}
			}
			if (Fail.Num()) { Break(Fail, {}); }
			continue;
		}

		if (!bLight && !bFallen && Crowded(bShot ? 0 : 1)) { GoLight(); }
		// 支えきれない。残った柱は立てたまま上の床と切り離し、ちょうつがいのように倒れさせる
		TArray<int32> Upper, Kick;
		for (int32 e = 0; e < Elements.Num(); ++e)
		{
			FElement& E = Elements[e];
			if (E.bReleased || !(E.Storey > S || (E.Storey == S && (E.Kind == EKind::Slab || E.Kind == EKind::Roof)))) { continue; }
			Upper.Add(e);
			// つながりの再計算は何かが外れたときだけ走るので、壁を1枚だけ外す（最上階では床を1枚）
			if (Kick.Num() == 0 && E.bStanding && (E.Kind == EKind::Panel || S == N - 1)) { Kick.Add(e); }
		}
		// 重心のすぐ後ろまでの柱はつぶれる。残すと、その上に釣り合って座ってしまうことがある
		if (S < N - 1) { for (int32 e : Cols[S]) { if (((FVector2D(Elements[e].Center) - Com) | Od) > -Bay * 0.2f) { Kick.Add(e); } } }
		Break(Kick, Upper);
		WakeSoon(Upper, Od);
		if (bLight) { LightTopple(S, C + Od * FMath::Max(0.0, Reach), Od, n > 0); }
		for (int32 e : Upper) { Elements[e].bStanding = false; }
		Falling.Add({ S, N - 1, Tuning.SnapAngle });
		bFallen = true;
		++Topples;
		UE_LOGF(LogTemp, Display, "SMASH topple storey=%d columns=%d com=(%.0f,%.0f)", S, n, Com.X, Com.Y);
		break;
	}
}

/** 倒れていく塊は、傾きが大きくなると曲げに耐えられず途中の階で折れる */
void ATower::SnapFalling()
{
	const TArray<FTransform3f>& CS = Poses();
	for (int32 i = Falling.Num() - 1; i >= 0; --i)
	{
		const FFalling G = Falling[i];
		if (G.Top - G.Bottom < 5) { Falling.RemoveAtSwap(i); continue; }
		const int32 Mid = (G.Top + G.Bottom) / 2 + FMath::RandRange(-1, 1);
		double Up = 0; int32 Num = 0;
		TArray<int32> Upper, Kick;
		for (int32 e = 0; e < Elements.Num(); ++e)
		{
			const FElement& E = Elements[e];
			if (E.bReleased || E.Storey > G.Top || E.Storey < G.Bottom) { continue; }
			if (E.Storey > Mid) { Upper.Add(e); }
			if (E.Storey == Mid)
			{
				Up += CS[E.Bone].GetRotation().GetUpVector().Z; ++Num;
				if (E.Kind == EKind::Column) { Kick.Add(e); } // 折れ目の柱は砕ける
			}
		}
		if (Num == 0 || Kick.Num() == 0) { Falling.RemoveAtSwap(i); continue; }
		if (FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Up / Num, -1.0, 1.0))) < G.Angle) { continue; }
		Break(Kick, Upper);
		WakeSoon(Upper);
		++Snaps;
		UE_LOGF(LogTemp, Display, "SMASH snap storey=%d", Mid);
		Falling[i] = { G.Bottom, Mid - 1, G.Angle + Tuning.SnapAngle };
		Falling.Add({ Mid + 1, G.Top, G.Angle + Tuning.SnapAngle * 0.7f });
	}
}

void ATower::Settle()
{
	FGeometryCollectionPhysicsProxy* Proxy = Comp->GetPhysicsProxy();
	FPhysScene_Chaos* Scene = GetWorld()->GetPhysicsScene();
	if (!Proxy || !Scene) { return; }
	Chaos::FPhysicsSolver* Solver = Scene->GetSolver();
	const int32 NumBones = Type->RestCS.Num();
	// 倒れ始めはとても遅いので、塊は折れたり切れたりした直後には固めない
	const bool bChunks = Age - LastBreak > 3;
	// 動く破片が多いときは、山の中で止まりかけている破片を早めに固める。0.25秒おきに続けて遅いことが条件なので、落ちている途中のものは当てはまらない
	static const bool bEarly = !FParse::Param(FCommandLine::Get(), TEXT("LateSettle"));
	const float Busy = bEarly ? FMath::Clamp((Frozen->Moving.load() - 900) / 900.f, 0.f, 1.f) : 0;
	// とても多いとき（1,500個〜）は、ゆっくり転がっているだけの破片も固める。調べる間隔も半分なので、3回続けて（0.24秒）遅いことを条件にして、投げ上がった頂点で止まらないようにする
	const float Jam = bEarly ? FMath::Clamp((Frozen->Moving.load() - 1500) / 400.f, 0.f, 1.f) : 0;
	Solver->EnqueueCommandImmediate([Solver, Proxy, NumBones, bChunks, Busy, Jam, Store = Frozen]()
	{
		TSet<int32> Seen; int32 Moving = 0;
		for (int32 b = 1; b < NumBones; ++b)
		{
			auto* Own = Proxy->GetParticle_Internal(b);
			auto* P = TopOf(Own);
			if (!P || P->Disabled() || P->ObjectState() != Chaos::EObjectStateType::Dynamic) { continue; }
			const int32 Id = P->UniqueIdx().Idx;
			bool bDone = false; Seen.Add(Id, &bDone);
			if (bDone) { continue; }
			++Moving;
			const bool bChunk = P != Own;
			if (bChunk && !bChunks) { Store->Still.Remove(Id); continue; }
			const float V = bChunk ? 10 : FMath::Lerp(35.f, 90.f, Busy) + 130 * Jam, W = bChunk ? 0.03f : FMath::Lerp(0.5f, 1.5f, Busy) + 2.5f * Jam;
			if (P->GetV().SizeSquared() > V * V || P->GetW().SizeSquared() > W * W) { Store->Still.Remove(Id); continue; }
			int32& N = Store->Still.FindOrAdd(Id);
			if (++N < (bChunk ? (Jam > 0 ? 12 : 6) : Jam <= 0 && Busy > 0.5f ? 2 : 3)) { continue; }
			Store->Still.Remove(Id);
			Solver->GetEvolution()->SetParticleObjectState(P, Chaos::EObjectStateType::Kinematic);
			P->SetV(Chaos::FVec3(0)); P->SetW(Chaos::FVec3(0));
			Store->Bones.Add(b);
		}
		Store->Moving = Moving;
		Store->Num = Store->Bones.Num();
	});
}

void ATower::Thaw(const FBox& Area)
{
	if (bLight) { for (FChunk& C : Chunks) { if (C.bRest && Area.IsInside(C.Pos)) { C.bRest = false; C.Still = C.Age = 0; bMoving = true; } } return; }
	FGeometryCollectionPhysicsProxy* Proxy = Comp->GetPhysicsProxy();
	FPhysScene_Chaos* Scene = GetWorld()->GetPhysicsScene();
	if (!Proxy || !Scene || Frozen->Num == 0) { return; }
	Chaos::FPhysicsSolver* Solver = Scene->GetSolver();
	Solver->EnqueueCommandImmediate([Solver, Proxy, Area, Store = Frozen]()
	{
		for (auto It = Store->Bones.CreateIterator(); It; ++It)
		{
			auto* P = TopOf(Proxy->GetParticle_Internal(*It));
			if (!P || P->Disabled()) { It.RemoveCurrent(); continue; }
			if (!Area.IsInside(FVector(P->GetX()))) { continue; }
			if (P->ObjectState() == Chaos::EObjectStateType::Kinematic)
			{
				Solver->GetEvolution()->SetParticleObjectState(P, Chaos::EObjectStateType::Dynamic);
				Solver->GetEvolution()->WakeParticle(P);
			}
			It.RemoveCurrent();
		}
		Store->Num = Store->Bones.Num();
	});
}

void ATower::RememberPositions()
{
	const bool bStill = bLight && !bMoving;
	if (bStill && bKept) { return; }
	bKept = bStill;
	const TArray<FTransform3f>& CS = Poses();
	LastPos.SetNumUninitialized(Elements.Num());
	for (int32 e = 0; e < Elements.Num(); ++e) { LastPos[e] = CS[Elements[e].Bone].GetTranslation(); }
}

bool ATower::PressOn(ATower& Other, float Dt)
{
	if (Other.bFallen || Other.bShoved || Other.bMelt || Dt <= 0 || LastPos.Num() != Elements.Num()) { return false; }
	const UTowerType& O = *Other.Type;
	const FVector OBase = Other.GetActorLocation(), Base = GetActorLocation();
	const FBox Box = FBox(OBase - FVector(O.Foot(), 0), OBase + FVector(O.Foot(), Other.Height())).ExpandBy(FVector(170, 170, 0));
	auto Touching = [&](const FVector& P)
	{
		const FVector L = P - OBase;
		const FVector2D H = O.HalfAt(L.Z) + FVector2D(170, 170);
		return L.Z > 0 && L.Z < Other.Height() && FMath::Abs(L.X) < H.X && FMath::Abs(L.Y) < H.Y;
	};
	if (!Comp->Bounds.GetBox().Intersect(Box) || Other.StandingRatio() < 0.35f) { return false; }

	// ひとかたまりのまま倒れてきて、隣の壁に触れている部材を集める
	const TArray<FTransform3f>& CS = Poses();
	FVector Mid = FVector::ZeroVector, Vel = FVector::ZeroVector;
	float Force = 0; int32 Num = 0;
	for (int32 e = 0; e < Elements.Num(); ++e)
	{
		const FElement& E = Elements[e];
		if (E.bStanding || E.bReleased) { continue; }
		const FVector3f L = CS[E.Bone].GetTranslation();
		const FVector P = Base + FVector(L);
		if (!Touching(P)) { continue; }
		const FVector V = FVector(L - LastPos[e]) / Dt;
		Mid += P; Vel += V; ++Num;
		Force += 0.3f + FMath::Min(V.Size(), 2500.0) / 300;
	}
	if (Num < 4) { return false; }
	Mid /= Num; Vel /= Num;
	Other.Load += Force * Dt;
	if (Other.Load < Tuning.ChainResist * O.NumColumns() / 25.f) { return false; }

	// 押された向き：当たった側から反対側へ。勢いがあればその向きも加える
	FVector D = (OBase - Mid).GetSafeNormal2D() + Vel.GetSafeNormal2D() * FMath::Min(Vel.Size2D() / 800, 0.8);
	Other.Knock(Mid, D.GetSafeNormal2D());
	UE_LOGF(LogTemp, Display, "SMASH shove hit z=%.0f elements=%d speed=%.0f dir=(%.2f,%.2f)", Mid.Z, Num, Vel.Size(), D.X, D.Y);
	return true;
}

void ATower::Knock(const FVector& Mid, const FVector& D)
{
	const UTowerType& O = *Type;
	const FVector OBase = GetActorLocation();
	bShoved = true;
	if (Crowded(1)) { GoLight(); }
	ReadState();
	// 当たった所を砕く
	const FVector2D Wide = O.HalfAt(Mid.Z - OBase.Z);
	const FVector Hit(FMath::Clamp(Mid.X, OBase.X - Wide.X, OBase.X + Wide.X), FMath::Clamp(Mid.Y, OBase.Y - Wide.Y, OBase.Y + Wide.Y), Mid.Z);
	Blast(Hit, D, 0.35f);
	if (O.IsMark()) { return; } // 部品ごとの崩れ方に任せる
	// 横から押されると、反対側の柱に力が集まってつぶれる。残った側を支点に、押された向きへ倒れる
	const int32 S = FMath::Clamp(FMath::FloorToInt32((Mid.Z - OBase.Z) / StoreyH * FMath::FRandRange(0.2f, 0.5f)), 0, FMath::Max(0, O.Floors - 5));
	const float Half = FMath::Abs(D.X) * O.Half(S).X + FMath::Abs(D.Y) * O.Half(S).Y;
	TArray<int32> Crush;
	for (int32 e = 0; e < Elements.Num(); ++e)
	{
		const FElement& E = Elements[e];
		if (E.Kind == EKind::Column && E.Storey == S && !E.bReleased && (E.Center | D) > -0.2f * Half) { Crush.Add(e); }
	}
	Break(Crush, {});
}

bool ATower::Bump(const FVector& At, const FVector& D)
{
	const double Now = GetWorld()->GetTimeSeconds();
	if (Now - RolledAt < 0.35) { return false; }
	RolledAt = Now;
	if (IsWhole()) { GoLight(); Knock(At, D); } else { Blast(At, D, 0.5f, 1.2f); }
	return true;
}

bool ATower::IsNearDebris() const
{
	static TArray<FVector> Rough; static uint64 At = 0;
	if (At != GFrameCounter)
	{
		At = GFrameCounter; Rough.Reset();
		for (const ATower* T : All) { if (!T->bLight && T->bTouched && (T->IsBusy() || T->Frozen->Moving.load() > 0)) { Rough.Add(T->GetActorLocation()); } }
	}
	return Rough.ContainsByPredicate([this](const FVector& P) { return FVector::DistSquared2D(P, GetActorLocation()) < FMath::Square(20000.0); });
}

void ATower::Tick(float Dt)
{
	struct FClock { double T = FPlatformTime::Seconds(); ~FClock() { ATower::CostTick += FPlatformTime::Seconds() - T; } } Clock;
	Super::Tick(Dt);
	// 破片などがぶつかって部材が外れたビルは、柱の計算を始める
	WakeTimer += Dt;
	Age += Dt; SettleTimer += Dt;
	if (bMelt) { HeatUp(Dt); }
	if (Lit > 0 && !Chunks.ContainsByPredicate([](const FChunk& C) { return C.Roll >= 0 && !C.bRest; }) && (bFallen || bMelt || LostKg > FullMass() * 0.04)) { SetLit(FMath::Max(0.f, Lit - Dt / 2.5f)); } // 停電
	StepAll(Dt);
	if (!bLight && bTouched && SettleTimer > (Frozen->Moving.load() > 1500 ? 0.12f : 0.25f) && !FParse::Param(FCommandLine::Get(), TEXT("NoSettle"))) { SettleTimer = 0; Settle(); }
	if (!bTouched && WakeTimer > 0.1f && Comp->bSolid && IsNearDebris()) { WakeTimer = 0; ReadState(); bTouched = NumReleased() > 0; if (bTouched) { Reveal(); } }
	for (int32 i = 0; i < Late.Num(); ++i)
	{
		if (--Late[i].Delay <= 0) { TFunction<void()> Run = MoveTemp(Late[i].Run); Late.RemoveAt(i--); Run(); }
	}
	for (int32 i = Pending.Num() - 1; i >= 0; --i)
	{
		if (--Pending[i].Delay <= 0) { TFunction<void()> Run = MoveTemp(Pending[i].Run); Pending.RemoveAt(i); Run(); }
	}
	SolveTimer += Dt;
	if (bQuiet && bLight && !bMoving) { SolveTimer = 0; } // 止まっていて、傷んでいく柱もない
	if (bTouched && SolveTimer > 0.05f) {
		bStrain = false;
		if (Type->IsMark()) { if (!bMelt) { GoLight(); StepParts(SolveTimer); } }
		else if (!bMelt) { Solve(SolveTimer); SnapFalling(); } // 溶けるビルは柱で支えない
		SolveTimer = 0;
		double Sum = 0;
		for (const FElement& E : Elements) { if (!E.bStanding && E.Kind != EKind::Foundation) { Sum += E.Mass; } }
		LostKg = FMath::Max(LostKg, Sum);
		bQuiet = bLight && !bMoving && !bStrain && !Type->IsMark();
	}
	else if (!bTouched) { SolveTimer = 0; }
}

bool ATower::Trace(const FVector& A, const FVector& B, float& OutT, bool bStandingOnly) const
{
	const TArray<FTransform3f>& CS = Poses();
	const FGeometryDynamicCollection* DC = Comp->GetDynamicCollection();
	if (!DC || CS.Num() < Type->RestCS.Num()) { return false; }
	OutT = 2;
	const FVector Base = GetActorLocation();
	if (!FMath::LineBoxIntersection(Comp->Bounds.GetBox().ExpandBy(200), A, B, B - A)) { return false; } // 遠いビルは調べない
	auto Test = [&](int32 Bone, const FVector& Half)
	{
		const FVector L0(CS[Bone].InverseTransformPosition(FVector3f(A - Base))), L1(CS[Bone].InverseTransformPosition(FVector3f(B - Base)));
		FVector HitPos, HitN; float T;
		if (FMath::LineExtentBoxIntersection(FBox(-Half, Half), L0, L1, FVector::ZeroVector, HitPos, HitN, T)) { OutT = FMath::Min(OutT, T); }
	};
	for (const FElement& E : Elements)
	{
		if (E.Kind == EKind::Foundation || (bStandingOnly && !E.bStanding)) { continue; }
		if (bLight)
		{
			if (E.bReleased) { for (int32 s : E.Shards) { Test(s, FVector(60)); } } else { Test(E.Bone, E.Half); }
			continue;
		}
		bool bWhole = true;
		for (int32 s : E.Shards) { if (!DC->GetHasParent(s)) { bWhole = false; Test(s, FVector(60)); } }
		if (bWhole) { Test(E.Bone, E.Half); }
	}
	return OutT <= 1;
}

float ATower::Tip() const
{
	if (Type->Tip <= 0)
	{
		for (const FElement& E : Type->Elements) { if (Type->RestCS.IsValidIndex(E.Bone)) { Type->Tip = FMath::Max(Type->Tip, Type->RestCS[E.Bone].GetTranslation().Z + (float)E.Half.Z); } }
	}
	return Type->Tip;
}

float ATower::StandingRatio() const
{
	int32 N = 0;
	for (const FElement& E : Elements) { N += E.bStanding; }
	return (float)N / FMath::Max(1, Elements.Num());
}

int32 ATower::NumReleased() const
{
	if (bQuiet && bLight && !bMoving) { return Released; } // 止まっている
	if (!bTouched && !Comp->bSolid) { return 0; }
	Released = 0;
	for (const FElement& E : Elements) { Released += E.bReleased; }
	return Released;
}

void ATower::AddStatus(int32& Standing, int32& Free, int32& Active, int32& Total) const
{
	Total += Elements.Num();
	for (const FElement& E : Elements) { Standing += E.bStanding; Free += E.bReleased; }
	if (const FGeometryDynamicCollection* DC = bLight ? nullptr : Comp->GetDynamicCollection()) { for (int32 i = 0; i < DC->Active.Num(); ++i) { Active += DC->Active[i]; } }
}

FString ATower::Top() const
{
	const TArray<FTransform3f>& CS = Poses();
	FVector Move = FVector::ZeroVector; double Up = 0; int32 N = 0, Bone = 0;
	for (const FElement& E : Elements)
	{
		if (E.Storey != Type->Floors - 1 || E.Kind != EKind::Slab || E.bReleased) { continue; }
		Move += FVector(CS[E.Bone].GetTranslation() - Type->RestCS[E.Bone].GetTranslation()); Up += CS[E.Bone].GetRotation().GetUpVector().Z; ++N; Bone = E.Bone;
	}
	if (N == 0) { return TEXT("roof broken"); }
	Move /= N;
	FString State;
	if (bLight) { State = TEXT("light"); }
	else if (auto* P = TopOf(Comp->GetPhysicsProxy()->GetParticle_Internal(Bone)))
	{
		State = FString::Printf(TEXT("state=%d v=%.0f mass=%.0f"), (int32)P->ObjectState(), P->GetV().Size(), P->M());
	}
	return FString::Printf(TEXT("at=(%.0f,%.0f) floors=%d topples=%d snaps=%d move=(%.0f,%.0f,%.0f) tilt=%.0f %ls"), GetActorLocation().X, GetActorLocation().Y, Type->Floors, Topples, Snaps, Move.X, Move.Y, Move.Z, FMath::RadiansToDegrees(FMath::Acos(FMath::Min(1.0, Up / N))), *State);
}
