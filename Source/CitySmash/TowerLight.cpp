// 軽い崩れ方。見た目のかけらと柱の計算は本格的なビルと同じで、ぶつかり合いの計算だけを簡単な動きに置き換える。
#include "City.h"
#include "Tower.h"
#include "Async/ParallelFor.h"
#include "GeometryCollection/GeometryCollectionComponent.h"
#include "GeometryCollectionProxyData.h"

namespace City
{
	constexpr double Cell = 250, MinX = -Wide - 3500, MinY = Quay - 5000;
	constexpr int32 Nx = (int32)(-2 * MinX / Cell), Ny = (int32)((Rows * RowGap + 13000) / Cell);
	static TArray<float> Pile;

	void ClearRubble() { Pile.Init(0, Nx * Ny); }
	static int32 Index(double X, double Y)
	{
		const int32 i = FMath::FloorToInt32((X - MinX) / Cell), j = FMath::FloorToInt32((Y - MinY) / Cell);
		return i < 0 || j < 0 || i >= Nx || j >= Ny ? INDEX_NONE : j * Nx + i;
	}
	void Raise(double X, double Y, double Top) { const int32 k = Index(X, Y); if (k != INDEX_NONE) { Pile[k] = FMath::Max(Pile[k], (float)(Top - Ground(Y))); } }
	double Rubble(double X, double Y) { const int32 k = Index(X, Y); return k == INDEX_NONE ? 0 : Pile[k]; }

	void Land(FVector& P, double Volume)
	{
		for (int32 Try = 0; Try < 6; ++Try)
		{
			// まわりで一番低いマスとの差が大きければ、そちらへ転がる
			const double Here = Ground(P.Y) + Rubble(P.X, P.Y);
			double Best = Here - 170; FVector To = P;
			for (int32 a = -1; a <= 1; ++a) for (int32 b = -1; b <= 1; ++b)
			{
				const double X = P.X + a * Cell, Y = P.Y + b * Cell, Z = Ground(Y) + Rubble(X, Y);
				if (Z < Best) { Best = Z; To = FVector(X, Y, 0); }
			}
			if (To.Equals(P)) { break; }
			P = To;
		}
		P.Z = Ground(P.Y) + Rubble(P.X, P.Y);
		const int32 k = Index(P.X, P.Y);
		if (k != INDEX_NONE) { Pile[k] += Volume / (Cell * Cell) * 1.7; }
	}
}

namespace
{
	constexpr double Bay = 500, StoreyH = 350;
	constexpr int32 Standing = -1, Loose = -2, Molten = -3;
}

TArray<ATower*> ATower::All;
double ATower::CostLight = 0, ATower::CostTick = 0;

bool ATower::Crowded(int32 Spare) const
{
	if (Type->IsHuge()) { return true; }
	int32 Busy = 0, Moving = 0, Nearby = 0;
	for (const ATower* T : All) { if (T != this) { Busy += T->IsBusy(); Moving += T->NumMoving(); Nearby += T->bLight && T->bMoving; } }
	// まわりで何棟も崩れている最中に細かい計算の1棟（破片2,000個以上）が重なると、上限を超える
	return Busy >= Tuning.HeavyMax - Spare || Moving > Tuning.MovingMax || Nearby >= 10;
}

void ATower::GoLight()
{
	if (bLight || bFallen) { return; }
	Reveal();
	ReadState();
	Pose = Comp->GetComponentSpaceTransforms3f();
	FGeometryDynamicCollection* DC = Comp->GetDynamicCollection();
	if (!DC || Pose.Num() != Type->RestCS.Num()) { return; }
	Comp->DestroyPhysicsState();
	for (int32 b = 0; b < Pose.Num(); ++b) { DC->SetHasParent(b, false); } // 以後は1つずつ、ビルから見た位置を直接入れる
	bLight = bTouched = true;
	Pending.Reset();
	InChunk.Init(Standing, Elements.Num());
	Bits.SetNum(Pose.Num());
	for (int32 e = 0; e < Elements.Num(); ++e)
	{
		if (Elements[e].Kind != EKind::Foundation && !Elements[e].bStanding) { Free(e, FVector::ZeroVector); }
	}
	UE_LOGF(LogTemp, Display, "SMASH light at=(%.0f,%.0f)", GetActorLocation().X, GetActorLocation().Y);
}

void ATower::Free(int32 e, const FVector& Vel)
{
	FElement& E = Elements[e];
	if (InChunk[e] == Loose) { return; }
	E.bReleased = true; E.bStanding = false;
	Broke(E, Pose[E.Bone].GetTranslation());
	InChunk[e] = Loose;
	for (int32 s : E.Shards)
	{
		FBit& B = Bits[s];
		B.State = 1; B.Life = 0;
		B.Vel = Vel + Dice.VRand() * Dice.FRandRange(50.f, 260.f);
		B.Axis = Dice.VRand(); B.Spin = Dice.FRandRange(0.5f, 5.f);
	}
	Pose[E.Bone].SetTranslation(FVector3f(0, 0, -1e6f)); // 部材としてはもう無い
}

void ATower::LightBreak(const TArray<int32>& Release, const TArray<int32>& Upper)
{
	for (int32 e : Release)
	{
		const int32 c = InChunk[e];
		Free(e, c >= 0 ? Chunks[c].Vel + (Chunks[c].W ^ (GetActorLocation() + FVector(Pose[Elements[e].Bone].GetTranslation()) - Chunks[c].Pos)) : FVector::ZeroVector);
	}
	// 上側を、もとの塊ごとに新しい塊へ移す
	TMap<int32, int32> Moved;
	for (int32 e : Upper)
	{
		const int32 From = InChunk[e];
		if (From == Loose) { continue; }
		int32* To = Moved.Find(From);
		if (!To)
		{
			FChunk C;
			if (From >= 0) { C = Chunks[From]; C.W *= 0.7; C.bHinge = false; C.bRest = false; C.Age = 0; }
			else { C.Rest = Elements[e].Center; C.Pos = GetActorLocation() + C.Rest; }
			To = &Moved.Add(From, Chunks.Add(C));
			if (From == Standing) { LastCut = *To; }
		}
		InChunk[e] = *To;
	}
	bMoving = true;
	bTouched = true;
	LastBreak = Age;
}

/** 切り離した塊を倒し始める。支えの柱が残っていれば、その端をちょうつがいにする */
void ATower::LightTopple(int32 Storey, const FVector2D& Edge, const FVector2D& Dir, bool bHinge)
{
	if (!Chunks.IsValidIndex(LastCut)) { return; }
	FChunk& C = Chunks[LastCut];
	const FVector2D D = Dir.IsNearlyZero() ? FVector2D(Dice.VRand()).GetSafeNormal() : Dir;
	C.W = FVector::UpVector ^ FVector(D, 0) * (bHinge ? 0.1 : 0.05);
	C.bHinge = bHinge;
	C.Hinge = GetActorLocation() + FVector(Edge, (Storey + 1) * StoreyH - 35);
}

double ATower::StandTop() const
{
	if (TopAt != GFrameCounter) { TopAt = GFrameCounter; TopZ = FindTop(); }
	return TopZ;
}

double ATower::FindTop() const
{
	if (!bTouched && !Type->IsMark()) { return GetActorLocation().Z + Type->Floors * StoreyH; }
	if (Type->IsMark())
	{
		double Z = 0;
		for (const FElement& E : Elements) { if (E.bStanding && E.Kind != EKind::Foundation) { Z = FMath::Max(Z, E.Center.Z + E.Half.Z); } }
		return GetActorLocation().Z + Z;
	}
	int32 Top = -1;
	for (const FElement& E : Elements) { if (E.bStanding && E.Kind == EKind::Slab) { Top = FMath::Max(Top, E.Storey); } }
	return GetActorLocation().Z + (Top + 1) * StoreyH;
}

void ATower::StandBoxes(TArray<FBox>& Out, double Margin) const
{
	const FVector O = GetActorLocation();
	const double Top = StandTop();
	for (int32 S = 0, E = 0; S < Type->Floors; S = E)
	{
		while (E < Type->Floors && Type->Half(E) == Type->Half(S)) { ++E; }
		if (O.Z + S * StoreyH + 1 > Top) { break; }
		const FVector H(Type->Half(S) + FVector2D(Margin, Margin), 0);
		Out.Add(FBox(O - H + FVector(0, 0, S * StoreyH), FVector(O.X + H.X, O.Y + H.Y, FMath::Min(Top, O.Z + E * StoreyH))));
	}
}

void ATower::PushBits(const FVector& Center, const FVector& Dir, double Radius, double Speed, double Length)
{
	const FVector Base = GetActorLocation();
	for (int32 b = 0; b < Bits.Num(); ++b)
	{
		if (Bits[b].State == 0) { continue; }
		const FVector P = Base + FVector(Pose[b].GetTranslation()), D = P - OnLine(Center, Dir, Length, P);
		if (D.SizeSquared() > Radius * Radius * 1.7) { continue; }
		const double Fall = FMath::Clamp(1.2 - D.Size() / (Radius * 1.6), 0.15, 1.0);
		Bits[b].Vel += (D.GetSafeNormal() + FVector(0, 0, 0.35) + Dir * Blow(Length)) * Speed * Fall * Dice.FRandRange(0.5f, 1.2f);
		Bits[b].State = 1; Bits[b].Life = 0;
	}
	bMoving = true;
}

void ATower::StepAll(double Dt)
{
	static uint64 At = 0;
	if (At == GFrameCounter) { return; }
	At = GFrameCounter;
	struct FClock { double T = FPlatformTime::Seconds(); ~FClock() { ATower::CostLight += FPlatformTime::Seconds() - T; } } Clock;

	// 物理の部品：待っている隣のビルに1棟ずつ用意し、近くで何も起きなくなったら片づける
	while (Soon.Num())
	{
		TWeakObjectPtr<ATower> T = Soon[0]; Soon.RemoveAt(0);
		if (T.IsValid() && !T->bLight && !T->Comp->bSolid) { T->Solidify(); break; }
	}
	if (Soon.Num() == 0)
	{
		for (ATower* T : All) { if (T->Comp->bSolid && !T->bLight && !T->bTouched && T->WakeTimer > 5) { T->Comp->bSolid = false; T->Comp->DestroyPhysicsState(); break; } }
	}

	TArray<ATower*> Go;
	for (ATower* T : All) { if (T->bLight && T->bMoving) { Go.Add(T); } else if (T->bLight) { T->Comp->Calm(true); } }
	if (Go.Num() == 0) { return; }
	ParallelFor(All.Num(), [](int32 i) { ATower* T = All[i]; T->Stand.Reset(); T->StandBoxes(T->Stand, 0); });
	// 転がる目玉の建物はほかのビルを倒すので、手分けせずに後で進める
	ParallelFor(Go.Num(), [&Go, Dt](int32 i) { if (!Go[i]->Type->IsMark()) { Go[i]->StepLight(Dt); } }, EParallelForFlags::Unbalanced);
	for (ATower* T : Go) { if (T->Type->IsMark()) { T->StepLight(Dt); } T->Hand(); }
}

void ATower::Hand()
{
	const FVector Base = GetActorLocation();
	for (const FFall& F : Falls)
	{
		const FElement& E = Elements[F.e];
		FBit& B = Bits[F.s];
		FVector P = F.P;
		B.From = FTransform3f(F.Q, FVector3f(P - Base));
		City::Land(P, 8 * E.Half.X * E.Half.Y * E.Half.Z / E.Shards.Num());
		// 平たい面を下にして、少し傾いて止まる
		const FVector Thin = E.Kind == EKind::Slab ? FVector::UpVector : E.Kind == EKind::Panel && E.Half.X > E.Half.Y ? FVector::RightVector : FVector::ForwardVector;
		const FVector Up = (FVector::UpVector + FVector(Dice.FRandRange(-0.45f, 0.45f), Dice.FRandRange(-0.45f, 0.45f), 0)).GetSafeNormal();
		const FQuat R = FQuat::FindBetweenNormals(Thin, Up) * FQuat(Thin, Dice.FRandRange(0.f, 6.28f));
		B.To = FTransform3f(FQuat4f(R), FVector3f(P + FVector(0, 0, 35) - Base));
		B.State = 2; B.Life = 0;
	}
	Falls.Reset();
	if (bMeltDone && Melts.Num()) { Harden(); }
	Comp->SetPose(MoveTemp(Ready), Around);
}

void ATower::StepLight(double Dt)
{
	if (!bMoving) { return; }
	Dt = FMath::Min(Dt, 1 / 30.0);
	const double G = 980 * Tuning.Gravity;
	const FVector Base = GetActorLocation();
	bMoving = false;

	// ぶつかる相手：近くでまだ立っているビルの箱
	struct FWall { FBox Box; };
	TArray<FWall> Walls;
	for (ATower* T : All)
	{
		if (T == this || FVector::DistSquared2D(T->GetActorLocation(), Base) > FMath::Square(9000.0)) { continue; }
		for (const FBox& B : T->Stand) { Walls.Add({ B.ExpandBy(FVector(30, 30, 0)) }); }
	}
	TArray<FBox> Mine; if (!Type->IsMark()) { Mine = Stand; }
	const double Stump = StandTop();
	int32 StumpHits = 0;

	TArray<TArray<int32>> Members; Members.SetNum(Chunks.Num());
	for (int32 e = 0; e < Elements.Num(); ++e) { if (InChunk[e] >= 0) { Members[InChunk[e]].Add(e); } }
	for (int32 c = 0; c < Chunks.Num(); ++c)
	{
		FChunk& C = Chunks[c];
		const TArray<int32>& List = Members[c];
		if (List.Num() == 0 || C.bRest) { continue; }
		if (C.Roll >= 0) { bMoving = true; StepRoll(c, List, Dt); continue; }
		bMoving = true;
		C.Age += Dt;

		// 重心を今の部材に合わせ直す
		FVector Rest = FVector::ZeroVector; double Mass = 0;
		for (int32 e : List) { Rest += Elements[e].Center * Elements[e].Mass; Mass += Elements[e].Mass; }
		Rest /= Mass;
		const FVector Shift = C.Rot.RotateVector(Rest - C.Rest);
		C.Vel += C.W ^ Shift; C.Pos += Shift; C.Rest = Rest;

		if (C.bHinge)
		{
			const FVector R = C.Pos - C.Hinge;
			C.W += (R ^ FVector(0, 0, -G)) / (R.SizeSquared() * 1.33) * Dt;
			const FQuat Turn(C.W.GetSafeNormal(), C.W.Size() * Dt);
			C.Rot = (Turn * C.Rot).GetNormalized();
			C.Pos = C.Hinge + Turn.RotateVector(R);
			C.Vel = C.W ^ (C.Pos - C.Hinge);
			if (C.Rot.GetUpVector().Z < (C.bLong ? 0.3 : 0.86)) { C.bHinge = false; }
		}
		else
		{
			C.Vel.Z -= G * Dt;
			C.Pos += C.Vel * Dt;
			C.Rot = (FQuat(C.W.GetSafeNormal(), C.W.Size() * Dt) * C.Rot).GetNormalized();
		}

		// 触れた部材のうち、速くぶつかったものは砕け、ゆっくりのものは塊を支える
		TArray<int32> Smash; FVector Touch = FVector::ZeroVector; int32 Num = 0; double Spread = 0;
		for (int32 e : List)
		{
			const FVector R = C.Rot.RotateVector(Elements[e].Center - C.Rest), P = C.Pos + R;
			Spread += R.SizeSquared();
			Pose[Elements[e].Bone] = FTransform3f(FQuat4f(C.Rot), FVector3f(P - Base));
			const FVector V = C.Vel + (C.W ^ R);
			double Floor = City::Ground(P.Y) + City::Rubble(P.X, P.Y) + 40;
			// 自分の残った下の階（段の所はその屋上）の上に落ちる
			double Roof = -1e9;
			if (!C.bHinge) { for (const FBox& B : Mine) { if (P.X > B.Min.X && P.X < B.Max.X && P.Y > B.Min.Y && P.Y < B.Max.Y) { Roof = B.Max.Z; } } }
			const bool bMine = Roof > Floor && Roof > Stump - 1;
			if (Roof > Floor) { Floor = Roof + 20; }
			bool bWall = false;
			for (const FWall& W : Walls) { if (W.Box.IsInside(P)) { bWall = true; break; } }
			if (bWall && V.SizeSquared() > 500 * 500) { Smash.Add(e); }
			else if (P.Z < Floor)
			{
				if (V.Z < -450) { Smash.Add(e); StumpHits += bMine; }
				else { Touch += R; ++Num; }
			}
		}
		Spread = FMath::Max(1e5, Spread / List.Num());
		for (int32 e : Smash)
		{
			const FVector R = FVector(Pose[Elements[e].Bone].GetTranslation()) + Base - C.Pos;
			const FVector V = C.Vel + (C.W ^ R), Out = FVector(R.X, R.Y, 0).GetSafeNormal();
			Free(e, FVector(V.X * 0.3, V.Y * 0.3, FMath::Abs(V.Z) * 0.08) + Out * FMath::Min(900.0, V.Size() * 0.35));
		}
		const double Lost = (double)Smash.Num() / List.Num();
		C.Vel *= 1 - FMath::Min(0.6, Lost * 0.9);
		C.W *= 1 - FMath::Min(0.5, Lost * 0.8);
		if (Num)
		{
			if (C.Vel.Z < 60) { C.Vel.Z += G * 1.7 * Dt; }
			C.W += (Touch / Num ^ FVector(0, 0, G * 1.1)) / Spread * Dt;
			C.Vel *= FMath::Exp(-3.5 * Dt); C.W *= FMath::Exp(-3 * Dt);
			C.Still = C.Vel.Size() < 90 && C.W.Size() < 0.06 ? C.Still + Dt : 0;
			if (C.Still > 0.35 || C.Age > 9) { C.bRest = true; C.Vel = C.W = FVector::ZeroVector; }
		}
		if (List.Num() - Smash.Num() < 14) { for (int32 e : List) { Free(e, C.Vel); } }
		for (int32 e : List)
		{
			if (InChunk[e] != c) { continue; }
			for (int32 s : Elements[e].Shards) { Pose[s] = FTransform3f(FQuat4f(C.Rot), FVector3f(C.Pos + C.Rot.RotateVector(FVector(Type->RestCS[s].GetTranslation()) - C.Rest) - Base)); }
		}
	}

	// 落ちてきた塊が、残った下の階を1階ずつ押しつぶす
	if (StumpHits > 2)
	{
		const int32 S = FMath::RoundToInt32((Stump - Base.Z) / StoreyH) - 1;
		for (int32 e = 0; e < Elements.Num(); ++e)
		{
			const FElement& E = Elements[e];
			if (InChunk[e] == Standing && E.Kind != EKind::Foundation && E.Storey >= S) { Free(e, FVector(E.Center.X, E.Center.Y, 0).GetSafeNormal() * Dice.FRandRange(200.f, 900.f)); }
		}
	}

	// ばらばらの破片：落ちて、積もって、止まる
	for (int32 e = 0; e < Elements.Num(); ++e)
	{
		if (InChunk[e] != Loose) { continue; }
		const FElement& E = Elements[e];
		for (int32 s : E.Shards)
		{
			FBit& B = Bits[s];
			if (B.State == 3) { continue; }
			bMoving = true;
			FVector P = Base + FVector(Pose[s].GetTranslation());
			FQuat4f Q = Pose[s].GetRotation();
			if (B.State == 1)
			{
				B.Vel.Z -= G * Dt;
				P += B.Vel * Dt;
				Q = (FQuat4f(FVector3f(B.Axis), B.Spin * Dt) * Q).GetNormalized();
				for (const FWall& W : Walls)
				{
					if (!W.Box.IsInside(P)) { continue; }
					// 立っているビルの壁：近い側へ押し戻す
					const FVector O = P - W.Box.GetCenter(), H = W.Box.GetExtent();
					const int32 A = H.X - FMath::Abs(O.X) < H.Y - FMath::Abs(O.Y) ? 0 : 1;
					const double Side = O[A] < 0 ? -1 : 1;
					P[A] = W.Box.GetCenter()[A] + Side * (H[A] + 5);
					B.Vel[A] = Side * FMath::Max(80.0, FMath::Abs(B.Vel[A]) * 0.3);
				}
				if (P.Z < City::Ground(P.Y) + City::Rubble(P.X, P.Y) + 30)
				{
					Falls.Add({ e, s, P, Q }); B.State = 4; // 積もる場所は Hand で決める
				}
				else { Pose[s] = FTransform3f(Q, FVector3f(P - Base)); }
			}
			if (B.State == 2)
			{
				B.Life += Dt;
				const float T = FMath::Min(1.f, B.Life / FMath::Clamp(FVector3f::Dist(B.From.GetTranslation(), B.To.GetTranslation()) / 900, 0.12f, 0.7f));
				Pose[s].Blend(B.From, B.To, FMath::InterpEaseOut(0.f, 1.f, T, 2.f));
				if (T >= 1) { B.State = 3; }
			}
		}
	}

	if (bMelt && !bMeltDone) { bMoving = true; StepMelt(); }

	Ready.SetNumUninitialized(Pose.Num());
	FBox3f Box(ForceInit);
	for (int32 b = 0; b < Pose.Num(); ++b)
	{
		Ready[b] = FTransform(Pose[b]);
		if (Pose[b].GetTranslation().Z > -9e5f) { Box += Pose[b].GetTranslation(); }
	}
	Around = FBox(Box).ExpandBy(400); // 部材の大きさの分
}

namespace
{
	constexpr float SagFrom = 0.8f, SagTime = 3.6f, CoolFrom = 3.2f, CoolTime = 6.5f; // やわらかくなり始める、沈みきるまで、冷え始める、冷めきるまで（秒。窓の光り方とひびは make_material.py）
	float Ease(float X) { X = FMath::Clamp(X, 0.f, 1.f); return X * X * (3 - 2 * X); }
}

bool ATower::Melt(float Delay, const FVector& Core)
{
	if (bMelt || StandingRatio() < 0.15f) { return false; }
	GoLight();
	if (!bLight) { return false; }
	const FVector Base = GetActorLocation();
	bMelt = bTouched = bMoving = true;
	MeltAge = -Delay;
	MeltTop = FMath::Max(700.0, StandTop() - Base.Z);
	const FVector2D To(Core - Base), Side = Type->HalfAt(0);
	const FVector2D Gap(FMath::Max(0.0, FMath::Abs(To.X) - Side.X), FMath::Max(0.0, FMath::Abs(To.Y) - Side.Y));
	const bool bHit = Gap.Size() < 400; // 柱が直撃した。溶ける間もなく、芯から光って一気に落ちる
	MeltRate = bHit ? 2.4f : Dice.FRandRange(0.92f, 1.08f);
	MeltLean = bHit ? 0.35f : Dice.FRandRange(1.05f, 1.35f);
	MeltDir = To.GetSafeNormal().GetRotated(Dice.FRandRange(-22.f, 22.f));
	if (MeltDir.IsNearlyZero()) { MeltDir = FVector2D(1, 0); }
	Comp->SetCustomPrimitiveDataFloat(3, Core.X); Comp->SetCustomPrimitiveDataFloat(4, Core.Y); Comp->SetCustomPrimitiveDataFloat(5, Gap.Size());
	const float A = Dice.FRand() * 6.28f, B = Dice.FRand() * 6.28f, C = Dice.FRand() * 6.28f;
	for (int32 e = 0; e < Elements.Num(); ++e)
	{
		const FElement& E = Elements[e];
		if (InChunk[e] != Standing || E.Kind == EKind::Foundation) { continue; }
		InChunk[e] = Molten;
		const FVector2D H = Type->HalfAt(E.Center.Z);
		for (int32 s : E.Shards)
		{
			const FVector3f P = Pose[s].GetTranslation();
			const float Q = FMath::Atan2(P.Y, P.X), In = FMath::Max(FMath::Abs(P.X) / H.X, FMath::Abs(P.Y) / H.Y);
			// 向きごとに、垂れる長さと広がる遠さを変える
			const float N = 0.5f + 0.28f * FMath::Sin(3 * Q + A) + 0.22f * FMath::Sin(11 * Q + B), W = 0.5f + 0.3f * FMath::Sin(2 * Q + C) + 0.2f * FMath::Sin(7 * Q + A);
			Melts.Add({ e, s, Pose[s], FMath::Clamp((In - 0.75f) / 0.2f, 0.f, 1.f), 200 + N * N * 2600, 0.55f + 0.6f * W, Dice.FRandRange(-1.f, 1.f) });
		}
	}
	return true;
}

/** 熱さを素材へ伝える。形が固まった後も、冷めきるまで続ける */
void ATower::HeatUp(float Dt)
{
	if (MeltAge > CoolFrom + CoolTime + 0.5f) { return; }
	MeltAge += Dt * (MeltAge < CoolFrom ? MeltRate : 1);
	const float T = FMath::Max(0.f, MeltAge);
	Comp->SetCustomPrimitiveDataFloat(0, MeltAge > 0 ? 1 - FMath::Clamp((T - CoolFrom) / CoolTime, 0.f, 1.f) : 0);
	Comp->SetCustomPrimitiveDataFloat(1, T);
	Comp->SetCustomPrimitiveDataFloat(2, Ease((T - SagFrom) / 1.5f) * 0.92f);
}

/** 飴のように：腰からやわらかくなって、柱に近い側がへこみ、柱のほうへ曲がりながらつぶれ、最後は溜まりになる */
void ATower::StepMelt()
{
	const FVector Base = GetActorLocation();
	const float M = Ease((MeltAge - SagFrom) / SagTime), Pool = Ease((M - 0.62f) / 0.38f);
	const FVector2D Foot = Type->HalfAt(0);
	const FVector3f D(MeltDir.X, MeltDir.Y, 0), Axis(-MeltDir.Y, MeltDir.X, 0); // Axisまわりに回すと、上がDへ倒れる
	bMeltDone = M >= 1;

	// 高さごとの、つぶれ方・曲がり・中心線の位置
	constexpr int32 N = 40;
	float Thin[N + 1], Bend[N + 1], Mid[N + 1], Tall[N + 1], Weak[N + 1];
	const float Left = FMath::Lerp(1.f, 0.075f, M), Step = MeltTop / N;
	for (int32 i = 0; i <= N; ++i)
	{
		const float U = (float)i / N;
		Weak[i] = FMath::Exp(-FMath::Square((U - 0.36f) / 0.2f));
		Thin[i] = FMath::Pow(Left, FMath::Lerp(0.35f + 1.5f * Weak[i], 1.f, M));
		const float Lean = MeltLean * Ease(M / 0.55f) * Ease((U - 0.08f) / 0.85f);
		Bend[i] = Lean * (1 - Pool);
		Mid[i] = i ? Mid[i - 1] + FMath::Sin(Lean) * Thin[i] * Step : 0;
		Tall[i] = i ? Tall[i - 1] + FMath::Cos(Bend[i]) * Thin[i] * Step : 0;
	}
	for (const FMelt& K : Melts)
	{
		const FVector3f R = K.Rest.GetTranslation();
		const EKind Kind = Elements[K.e].Kind;
		const float At = FMath::Clamp(R.Z / Step, 0.f, N - 0.001f); const int32 i = At; const float F = At - i;
		auto Get = [i, F](const float* V) { return FMath::Lerp(V[i], V[i + 1], F); };
		const float C = Get(Thin), Q = Get(Bend), Over = FMath::Max(0.f, R.Z - MeltTop) * C;
		// つぶれた分だけ横へふくらみ、腰は柱に近い側からへこむ。床と柱は中へ引っ込め、とろけた壁で包む
		const float Wave = FMath::Sin(R.X * 0.0031f + MeltTop) * FMath::Sin(R.Z * 0.0023f + Base.X) + FMath::Sin(R.Y * 0.0037f + R.Z * 0.0016f);
		float Wide = 1 + 0.22f * (1 - C) + 0.05f * Wave * FMath::Min(1.f, M * 4) + Pool * K.Reach;
		if (Kind == EKind::Slab || Kind == EKind::Column) { Wide *= 1 - 0.16f * FMath::Min(1.f, M * 6) * (1 - Pool); }
		if (Kind == EKind::Roof) { Wide *= 1 - 0.6f * FMath::Min(1.f, M * 6); }
		float Along = (R | D) * Wide; const float Across = (R | Axis) * Wide;
		if (Along > 0) { Along *= 1 - 0.6f * Get(Weak) * Ease(M / 0.3f) * (1 - Pool); }
		const float Drop = K.Drip * K.Edge * Ease(M / 0.5f) * (1 - Pool);
		FVector3f P = D * (Get(Mid) + Along * FMath::Cos(Q) + Over * FMath::Sin(Q)) + Axis * Across;
		P.Z = Get(Tall) + Over * FMath::Cos(Q) - Along * FMath::Sin(Q) - Drop + K.Bump * 40 * M;
		// 溜まりは真ん中が高く、縁へ行くほど薄い
		P.Z *= 1 - 0.75f * Pool * FMath::Min(1.f, FMath::Max(FMath::Square(R.X / Foot.X), FMath::Square(R.Y / Foot.Y)));
		if (Kind == EKind::Roof) { P.Z -= FMath::Min(FMath::Max(0.f, P.Z), 500 * FMath::Min(1.f, M * 5)); } // 屋上の物は、先に溶けて埋もれる
		if (M > 0) { P.Z = FMath::Max(P.Z, (float)(City::Ground(Base.Y + P.Y) - Base.Z) + 25 + 15 * K.Bump); }
		const float Slack = 1 + 0.12f * FMath::Min(1.f, M * 6); // 曲げた外側に、すき間ができないように
		const FVector3f S(Wide * Slack, Wide * Slack, FMath::Clamp(C + Drop / 2500, 0.09f, 1.f) * Slack);
		Pose[K.s] = FTransform3f(FQuat4f(Axis, Q) * K.Rest.GetRotation(), P, S);
		FElement& E = Elements[K.e];
		if (E.bStanding && P.Z < R.Z * 0.6f - 50)
		{
			E.bStanding = false; E.bReleased = true;
			Pose[E.Bone].SetTranslation(FVector3f(0, 0, -1e6f));
		}
		if (K.Edge > 0.5f && M > 0 && Dice.FRand() < 0.0011f) { SteamAt.Add(Base + FVector(P)); }
	}
}

void ATower::Harden()
{
	const FVector Base = GetActorLocation();
	for (const FMelt& K : Melts)
	{
		FElement& E = Elements[K.e]; E.bStanding = false; E.bReleased = true;
		Pose[E.Bone].SetTranslation(FVector3f(0, 0, -1e6f));
		const FVector P = Base + FVector(Pose[K.s].GetTranslation());
		City::Raise(P.X, P.Y, P.Z);
	}
	UE_LOGF(LogTemp, Display, "SMASH molten at=(%.0f,%.0f)", Base.X, Base.Y);
	Melts.Reset();
}
