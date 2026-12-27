// 軽い崩れ方。見た目のかけらと柱の計算は本格的なビルと同じで、ぶつかり合いの計算だけを簡単な動きに置き換える。
#include "City.h"
#include "Tower.h"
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
	constexpr int32 Standing = -1, Loose = -2;
}

TArray<ATower*> ATower::All;
double ATower::CostLight = 0, ATower::CostTick = 0;

bool ATower::Crowded(int32 Spare) const
{
	int32 Busy = 0, Moving = 0, Around = 0;
	for (const ATower* T : All) { if (T != this) { Busy += T->IsBusy(); Moving += T->NumMoving(); Around += T->bLight && T->bMoving; } }
	// まわりで何棟も崩れている最中に細かい計算の1棟（破片2,000個以上）が重なると、上限を超える
	return Busy >= Tuning.HeavyMax - Spare || Moving > Tuning.MovingMax || Around >= 10;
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
		B.Vel = Vel + FMath::VRand() * FMath::FRandRange(50.f, 260.f);
		B.Axis = FMath::VRand(); B.Spin = FMath::FRandRange(0.5f, 5.f);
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
	const FVector2D D = Dir.IsNearlyZero() ? FVector2D(FMath::VRand()).GetSafeNormal() : Dir;
	C.W = FVector::UpVector ^ FVector(D, 0) * (bHinge ? 0.1 : 0.05);
	C.bHinge = bHinge;
	C.Hinge = GetActorLocation() + FVector(Edge, (Storey + 1) * StoreyH - 35);
}

double ATower::StandTop() const
{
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
		while (E < Type->Floors && Type->Inset(E) == Type->Inset(S)) { ++E; }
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
		Bits[b].Vel += (D.GetSafeNormal() + FVector(0, 0, 0.35) + Dir * Blow(Length)) * Speed * Fall * FMath::FRandRange(0.5f, 1.2f);
		Bits[b].State = 1; Bits[b].Life = 0;
	}
	bMoving = true;
}

void ATower::StepLight(double Dt)
{
	if (!bMoving) { return; }
	struct FClock { double T = FPlatformTime::Seconds(); ~FClock() { ATower::CostLight += FPlatformTime::Seconds() - T; } } Clock;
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
		TArray<FBox> Boxes; T->StandBoxes(Boxes, 30);
		for (const FBox& B : Boxes) { Walls.Add({ B }); }
	}
	TArray<FBox> Mine; StandBoxes(Mine, 0);
	const double Stump = StandTop();
	int32 StumpHits = 0;

	TArray<TArray<int32>> Members; Members.SetNum(Chunks.Num());
	for (int32 e = 0; e < Elements.Num(); ++e) { if (InChunk[e] >= 0) { Members[InChunk[e]].Add(e); } }
	for (int32 c = 0; c < Chunks.Num(); ++c)
	{
		FChunk& C = Chunks[c];
		const TArray<int32>& List = Members[c];
		if (List.Num() == 0 || C.bRest) { continue; }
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
			if (C.Rot.GetUpVector().Z < 0.86) { C.bHinge = false; }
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
			if (InChunk[e] == Standing && E.Kind != EKind::Foundation && E.Storey >= S) { Free(e, FVector(E.Center.X, E.Center.Y, 0).GetSafeNormal() * FMath::FRandRange(200.f, 900.f)); }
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
					B.From = FTransform3f(Q, FVector3f(P - Base));
					City::Land(P, 8 * E.Half.X * E.Half.Y * E.Half.Z / E.Shards.Num());
					// 平たい面を下にして、少し傾いて止まる
					const FVector Thin = E.Kind == EKind::Slab ? FVector::UpVector : E.Kind == EKind::Panel && E.Half.X > E.Half.Y ? FVector::RightVector : FVector::ForwardVector;
					const FVector Up = (FVector::UpVector + FVector(FMath::FRandRange(-0.45f, 0.45f), FMath::FRandRange(-0.45f, 0.45f), 0)).GetSafeNormal();
					const FQuat R = FQuat::FindBetweenNormals(Thin, Up) * FQuat(Thin, FMath::FRandRange(0.f, 6.28f));
					B.To = FTransform3f(FQuat4f(R), FVector3f(P + FVector(0, 0, 35) - Base));
					B.State = 2; B.Life = 0;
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

	TArray<FTransform> Out; Out.SetNumUninitialized(Pose.Num());
	for (int32 b = 0; b < Pose.Num(); ++b) { Out[b] = FTransform(Pose[b]); }
	Comp->SetRestState(MoveTemp(Out));
}
