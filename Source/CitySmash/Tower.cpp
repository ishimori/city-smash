#include "Tower.h"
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
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PhysicsProxy/GeometryCollectionPhysicsProxy.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	constexpr float Bay = 500, StoreyH = 350, SlabT = 35, ColW = 60;
	constexpr int32 Bays = 4;
	constexpr float Origin = -Bay * Bays / 2;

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
	FSolid Clip(const FSolid& In, const FVector& N, double D)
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
				const double a = (N | A) - D, b = (N | B) - D;
				if (a <= 0) { G.V.Add(A); }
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
			FFace Cap; Cap.N = N; Cap.bCut = true;
			for (const FVector& R : Rim)
			{
				if (Cap.V.Num() == 0 || FVector::DistSquared(Cap.V.Last(), R) > 0.01) { Cap.V.Add(R); }
			}
			if (Cap.V.Num() >= 3) { Out.Add(Cap); }
		}
		return Out;
	}

	/** 箱を不揃いなかけらに割る */
	TArray<FSolid> Shatter(const FVector& Half, int32 Num, FRandomStream& Rng)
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
			FSolid P = MakeBox(Half);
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
	Get(TEXT("Volume"), Volume);
	Get(TEXT("AutoSlow"), AutoSlow);
}

ATower::ATower()
{
	PrimaryActorTick.bCanEverTick = true;
	Comp = CreateDefaultSubobject<UGeometryCollectionComponent>(TEXT("Tower"));
	Comp->SetMobility(EComponentMobility::Movable);
	RootComponent = Comp;
}

void ATower::MakeElements()
{
	TMap<FIntVector4, int32> Col, Slab;
	auto Add = [&](EKind K, int32 S, const FVector& C, const FVector& H)
	{
		FElement E; E.Kind = K; E.Storey = S; E.Center = C; E.Half = H;
		E.Mass = H.X * H.Y * H.Z * 8e-6f * 2400;
		return Elements.Add(E);
	};
	auto Link = [&](int32 A, int32 B) { Elements[A].Links.AddUnique(B); Elements[B].Links.AddUnique(A); };

	for (int32 S = -1; S < Tuning.Floors; ++S)
	{
		const float Z0 = S * StoreyH;
		if (S >= 0)
		{
			for (int32 i = 0; i <= Bays; ++i) for (int32 j = 0; j <= Bays; ++j)
			{
				const int32 C = Add(EKind::Column, S, FVector(Origin + i * Bay, Origin + j * Bay, Z0 + (StoreyH - SlabT) / 2), FVector(ColW / 2, ColW / 2, (StoreyH - SlabT) / 2));
				Col.Add(FIntVector4(S, i, j, 0), C);
				for (int32 a = i - 1; a <= i; ++a) for (int32 b = j - 1; b <= j; ++b)
				{
					if (const int32* Below = Slab.Find(FIntVector4(S - 1, a, b, 0))) { Link(C, *Below); }
				}
			}
		}
		for (int32 i = 0; i < Bays; ++i) for (int32 j = 0; j < Bays; ++j)
		{
			// 端の床は柱の外面まで広げる
			FVector Lo(Origin + i * Bay, Origin + j * Bay, Z0 + StoreyH - SlabT), Hi(Lo.X + Bay, Lo.Y + Bay, Z0 + StoreyH);
			if (i == 0) { Lo.X -= ColW / 2; } if (i == Bays - 1) { Hi.X += ColW / 2; }
			if (j == 0) { Lo.Y -= ColW / 2; } if (j == Bays - 1) { Hi.Y += ColW / 2; }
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
		for (int32 Side = 0; Side < 4; ++Side) for (int32 k = 0; k < Bays; ++k)
		{
			const bool bX = Side < 2; // 面の向き
			const int32 Edge = (Side % 2) ? Bays : 0;
			const float Along = Origin + (k + 0.5f) * Bay, Fixed = Origin + Edge * Bay;
			const FVector C = bX ? FVector(Fixed, Along, Z0 + 70) : FVector(Along, Fixed, Z0 + 70);
			const FVector H = bX ? FVector(12, (Bay - ColW) / 2 - 1, 70) : FVector((Bay - ColW) / 2 - 1, 12, 70);
			const int32 P = Add(EKind::Panel, S, C, H);
			const int32 a = bX ? (Edge ? Bays - 1 : 0) : k, b = bX ? k : (Edge ? Bays - 1 : 0);
			Link(P, Slab[FIntVector4(S - 1, a, b, 0)]);
			Link(P, Col[FIntVector4(S, bX ? Edge : k, bX ? k : Edge, 0)]);
			Link(P, Col[FIntVector4(S, bX ? Edge : k + 1, bX ? k + 1 : Edge, 0)]);
		}
	}
}

void ATower::MakeCollection()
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
		const int32 N = E.Kind == EKind::Slab ? 5 : E.Kind == EKind::Column ? 3 : E.Kind == EKind::Panel ? 2 : 1;
		for (FSolid& P : Shatter(E.Half, N, Rng))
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
		const FLinearColor Outer = E.Kind == EKind::Panel ? FLinearColor(0.50f + Tint, 0.53f + Tint, 0.56f + Tint)
			: E.Kind == EKind::Column ? FLinearColor(0.36f + Tint, 0.37f + Tint, 0.38f + Tint) : FLinearColor(0.24f + Tint, 0.25f + Tint, 0.26f + Tint);
		FBox Bounds(ForceInit);
		float R0 = 1e9f, R1 = 0;
		for (const FFace& Face : Sh.Poly)
		{
			const FVector3f N(Face.N);
			const FVector3f T = FVector3f((Face.V[1] - Face.V[0]).GetSafeNormal());
			const int32 First = v;
			for (const FVector& P : Face.V)
			{
				const FVector L = P - Sh.Center;
				GC.Vertex[v] = FVector3f(L); GC.Normal[v] = N; GC.TangentU[v] = T; GC.TangentV[v] = FVector3f::CrossProduct(N, T);
				UV[v] = FVector2f(0, 0);
				GC.Color[v] = Face.bCut ? FLinearColor(0.62f, 0.60f, 0.56f) : Outer;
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
	GC.Sections[0].MaterialID = 0; GC.Sections[0].FirstIndex = 0; GC.Sections[0].NumTriangles = NumF;
	GC.Sections[0].MinVertexIndex = 0; GC.Sections[0].MaxVertexIndex = NumV - 1;
	FGeometryCollectionClusteringUtility::UpdateHierarchyLevelOfChildren(&GC, INDEX_NONE);

	// どの部材どうしがつながっているかを、自動推定に任せず明示する
	GeometryCollection::Facades::FCollectionConnectionGraphFacade Graph(GC);
	Graph.DefineSchema();
	Chaos::Facades::FCollectionAnchoringFacade Anchor(GC);
	Anchor.AddAnchoredAttribute();
	for (const FElement& E : Elements)
	{
		for (int32 L : E.Links) { if (Elements[L].Bone > E.Bone) { Graph.Connect(E.Bone, Elements[L].Bone); } }
		for (int32 a = 0; a < E.Shards.Num(); ++a) for (int32 b = a + 1; b < E.Shards.Num(); ++b) { Graph.Connect(E.Shards[a], E.Shards[b]); }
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
	Collection->bSupportRayTracing = false;
	FGeometryCollectionCollisionTypeData& Shape = Collection->GetDefaultSizeSpecificData().CollisionShapes[0];
	Shape.CollisionType = ECollisionTypeEnum::Chaos_Volumetric;
	Shape.ImplicitType = EImplicitTypeEnum::Chaos_Implicit_Convex;
	Shape.CollisionMarginFraction = 0.01f;

	Collection->UpdateConvexGeometry();
	Collection->InvalidateCollection();
	FSharedSimulationParameters Params;
	Collection->GetSharedSimulationParams(Params);
	Params.MaximumMassClamp = 1e6f;
	Chaos::FErrorReporter Errors;
	BuildSimulationData(Errors, GC, Params);
	Collection->CacheMaterialDensity();
#if WITH_EDITOR
	Collection->RebuildRenderData();
#endif
}

void ATower::Build(const FTuning& InTuning)
{
	const double T0 = FPlatformTime::Seconds();
	Tuning = InTuning;
	if (IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(TEXT("p.chaos.MinContactSpeedForStrainEval"))) { V->Set(Tuning.MinImpactSpeed); }
	AWorldSettings* WS = GetWorld()->GetWorldSettings();
	WS->bGlobalGravitySet = true;
	WS->GlobalGravityZ = -980.f * Tuning.Gravity;
	MakeElements();
	MakeCollection();
	Comp->SetCollisionProfileName(TEXT("BlockAll"));
	Comp->SetRestCollection(Collection, true);
	Comp->RecreatePhysicsState(); // 壊れにくさの設定は物理を作った後に写されるので、作り直して効かせる
	Comp->MarkRenderStateDirty();
	UE_LOGF(LogTemp, Display, "SMASH build elements=%d bones=%d %.2fs", Elements.Num(), RestCS.Num(), FPlatformTime::Seconds() - T0);
}

void ATower::Break(const TArray<int32>& Release, const TArray<int32>& Upper)
{
	FGeometryCollectionPhysicsProxy* Proxy = Comp->GetPhysicsProxy();
	FPhysScene_Chaos* Scene = GetWorld()->GetPhysicsScene();
	if (!Proxy || !Scene || Release.Num() == 0) { return; }
	TArray<int32> Bones, UpperBones;
	for (int32 e : Release) { Bones.Add(Elements[e].Bone); Elements[e].bReleased = true; Elements[e].bStanding = false; }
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
}

void ATower::Blast(const FVector& Center, const FVector& Dir)
{
	ReadState();
	const TArray<FTransform3f>& CS = Comp->GetComponentSpaceTransforms3f();
	FRandomStream Rng(FMath::Rand());
	TArray<int32> Hit, Shatter, Push;
	for (int32 e = 0; e < Elements.Num(); ++e)
	{
		const FElement& E = Elements[e];
		if (E.Kind == EKind::Foundation) { continue; }
		const FTransform3f& T = CS[E.Bone];
		const FVector L(T.InverseTransformPosition(FVector3f(Center)));
		const float D = FMath::Sqrt(FBox(-E.Half, E.Half).ComputeSquaredDistanceToPoint(L)); // 部材の表面までの距離
		const float R = Tuning.BlastRadius * Rng.FRandRange(0.8f, 1.1f);
		if (D < R)
		{
			Push.Add(e);
			if (!E.bReleased) { Hit.Add(e); }
			if (D < R * 0.75f) { Shatter.Add(e); }
		}
	}
	Break(Hit, {});
	UE_LOGF(LogTemp, Display, "SMASH blast z=%.0f hit=%d push=%d", Center.Z, Hit.Num(), Push.Num());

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
	const float Speed = Tuning.BlastSpeed, Radius = Tuning.BlastRadius;
	Pending.Add({ 4, [OnPhysics, PushBones, Center, Dir, Speed, Radius]()
	{
		OnPhysics([PushBones, Center, Dir, Speed, Radius](Chaos::FPhysicsSolver* Solver, FGeometryCollectionPhysicsProxy* Proxy)
		{
			for (int32 b : PushBones)
			{
				auto* P = Proxy->GetParticle_Internal(b);
				if (!P || P->Disabled() || P->Parent() || P->ObjectState() == Chaos::EObjectStateType::Kinematic) { continue; }
				const FVector D = P->GetX() - Center;
				const float Fall = FMath::Clamp(1.2f - D.Size() / (Radius * 1.6f), 0.15f, 1.f);
				// 外へ押し出しつつ、少し上と、着弾してきた側へ吹き返す
				const FVector V = (D.GetSafeNormal() + FVector(0, 0, 0.35f) - Dir * 0.45f) * Speed * Fall * FMath::FRandRange(0.5f, 1.2f);
				P->SetV(P->GetV() + V);
				P->SetW(FMath::VRand() * FMath::FRandRange(0.5f, 4.f));
				Solver->GetEvolution()->WakeParticle(P);
			}
		});
	} });
}

void ATower::ReadState()
{
	const FGeometryDynamicCollection* DC = Comp->GetDynamicCollection();
	if (!DC) { return; }
	const TArray<FTransform3f>& CS = Comp->GetComponentSpaceTransforms3f();
	for (FElement& E : Elements)
	{
		if (E.Kind == EKind::Foundation) { continue; }
		// 一度崩れ始めると残りは「内部のかたまり」に組み直される。その親が動かない種類なら、まだ地面とつながっている
		const Chaos::EInternalClusterType Group = (Chaos::EInternalClusterType)DC->GetInternalClusterParentTypeAttribute()[E.Bone];
		if (!DC->GetHasParent(E.Bone) && Group == Chaos::EInternalClusterType::None) { E.bReleased = true; }
		if (Group == Chaos::EInternalClusterType::Dynamic) { E.bStanding = false; }
		if (E.bStanding && (E.bReleased || FVector3f::DistSquared(CS[E.Bone].GetTranslation(), RestCS[E.Bone].GetTranslation()) > 100)) { E.bStanding = false; }
	}
}

void ATower::Solve(float Dt)
{
	ReadState();
	// 階ごとに、その上の重さと重心を、残った柱でどう分け合うかを求める（平らな床を柱が支える近似）
	const int32 N = Tuning.Floors;
	TArray<double> W; TArray<FVector2D> M; TArray<TArray<int32>> Cols;
	W.Init(0, N + 1); M.Init(FVector2D::ZeroVector, N + 1); Cols.SetNum(N);
	double Full = 0;
	for (int32 e = 0; e < Elements.Num(); ++e)
	{
		const FElement& E = Elements[e];
		if (E.Kind == EKind::Foundation) { continue; }
		if (E.Storey == 0) { Full += E.Mass; }
		if (!E.bStanding) { continue; }
		// 柱と壁はその階の柱より下、床はその階の柱が支える
		const int32 K = E.Kind == EKind::Slab ? E.Storey : E.Storey - 1;
		if (K >= 0) { W[K] += E.Mass; M[K] += FVector2D(E.Center) * E.Mass; }
		if (E.Kind == EKind::Column) { Cols[E.Storey].Add(e); }
	}
	for (int32 S = N - 2; S >= 0; --S) { W[S] += W[S + 1]; M[S] += M[S + 1]; }

	const int32 NumCols = (Bays + 1) * (Bays + 1);
	for (int32 S = 0; S < N; ++S)
	{
		if (W[S] <= 0) { break; }
		const int32 n = Cols[S].Num();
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
		const double Design = Full * (N - S) / NumCols;

		TArray<int32> Fail;
		if (!bTopple)
		{
			for (int32 e : Cols[S])
			{
				const FVector2D R = FVector2D(Elements[e].Center) - C;
				const double Ratio = W[S] * (1.0 / n + (R | G)) / Design;
				if (Ratio > Tuning.ColumnCapacity)
				{
					Elements[e].Damage += (Ratio - Tuning.ColumnCapacity) * Tuning.FailSpeed * Dt;
					if (Elements[e].Damage > 1) { Fail.Add(e); }
				}
			}
			if (Fail.Num()) { Break(Fail, {}); }
			continue;
		}

		// 支えきれない。残った柱は立てたまま上の床と切り離し、ちょうつがいのように倒れさせる
		TArray<int32> Upper, Kick;
		for (int32 e = 0; e < Elements.Num(); ++e)
		{
			FElement& E = Elements[e];
			if (E.bReleased || !(E.Storey > S || (E.Storey == S && E.Kind == EKind::Slab))) { continue; }
			Upper.Add(e);
			// つながりの再計算は何かが外れたときだけ走るので、壁を1枚だけ外す（最上階では床を1枚）
			if (Kick.Num() == 0 && E.bStanding && (E.Kind == EKind::Panel || S == N - 1)) { Kick.Add(e); }
		}
		Break(Kick, Upper);
		for (int32 e : Upper) { Elements[e].bStanding = false; }
		Falling.Add({ S, N - 1, Tuning.SnapAngle });
		UE_LOGF(LogTemp, Display, "SMASH topple storey=%d columns=%d com=(%.0f,%.0f)", S, n, Com.X, Com.Y);
		break;
	}
}

/** 倒れていく塊は、傾きが大きくなると曲げに耐えられず途中の階で折れる */
void ATower::SnapFalling()
{
	const TArray<FTransform3f>& CS = Comp->GetComponentSpaceTransforms3f();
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
		++Snaps;
		UE_LOGF(LogTemp, Display, "SMASH snap storey=%d", Mid);
		Falling[i] = { G.Bottom, Mid - 1, G.Angle + Tuning.SnapAngle };
		Falling.Add({ Mid + 1, G.Top, G.Angle + Tuning.SnapAngle * 0.7f });
	}
}

void ATower::Tick(float Dt)
{
	Super::Tick(Dt);
	for (int32 i = Pending.Num() - 1; i >= 0; --i)
	{
		if (--Pending[i].Delay <= 0) { TFunction<void()> Run = MoveTemp(Pending[i].Run); Pending.RemoveAt(i); Run(); }
	}
	SolveTimer += Dt;
	if (bTouched && SolveTimer > 0.05f) { Solve(SolveTimer); SnapFalling(); SolveTimer = 0; }
	else if (!bTouched) { SolveTimer = 0; }
}

bool ATower::Trace(const FVector& A, const FVector& B, float& OutT, bool bStandingOnly) const
{
	const TArray<FTransform3f>& CS = Comp->GetComponentSpaceTransforms3f();
	const FGeometryDynamicCollection* DC = Comp->GetDynamicCollection();
	if (!DC || CS.Num() < RestCS.Num()) { return false; }
	OutT = 2;
	auto Test = [&](int32 Bone, const FVector& Half)
	{
		const FVector L0(CS[Bone].InverseTransformPosition(FVector3f(A))), L1(CS[Bone].InverseTransformPosition(FVector3f(B)));
		FVector HitPos, HitN; float T;
		if (FMath::LineExtentBoxIntersection(FBox(-Half, Half), L0, L1, FVector::ZeroVector, HitPos, HitN, T)) { OutT = FMath::Min(OutT, T); }
	};
	for (const FElement& E : Elements)
	{
		if (E.Kind == EKind::Foundation || (bStandingOnly && !E.bStanding)) { continue; }
		bool bWhole = true;
		for (int32 s : E.Shards) { if (!DC->GetHasParent(s)) { bWhole = false; Test(s, FVector(60)); } }
		if (bWhole) { Test(E.Bone, E.Half); }
	}
	return OutT <= 1;
}

float ATower::StandingRatio() const
{
	int32 N = 0;
	for (const FElement& E : Elements) { N += E.bStanding; }
	return (float)N / FMath::Max(1, Elements.Num());
}

int32 ATower::NumReleased() const
{
	int32 N = 0;
	for (const FElement& E : Elements) { N += E.bReleased; }
	return N;
}

FString ATower::Status() const
{
	int32 Standing = 0, Free = 0, Active = 0;
	for (const FElement& E : Elements) { Standing += E.bStanding; Free += E.bReleased; }
	if (const FGeometryDynamicCollection* DC = Comp->GetDynamicCollection()) { for (int32 i = 0; i < DC->Active.Num(); ++i) { Active += DC->Active[i]; } }
	return FString::Printf(TEXT("standing=%d released=%d/%d active=%d"), Standing, Free, Elements.Num(), Active);
}
