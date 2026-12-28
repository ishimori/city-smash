#include "Street.h"
#include "Algo/BinarySearch.h"
#include "City.h"
#include "Shapes.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

namespace
{
	const FVector CarHalf(265, 108, 82), TreeHalf(60, 60, 330), LampHalf(20, 20, 420);

	/** 坂の傾きに合わせた向き */
	FQuat OnGround(const FVector& P, double Yaw)
	{
		const double Slope = (City::Ground(P.Y + 60) - City::Ground(P.Y - 60)) / 120;
		const FVector Up = FVector(0, -Slope, 1).GetSafeNormal();
		return FQuat::FindBetweenNormals(FVector::UpVector, Up) * FRotator(0, Yaw, 0).Quaternion();
	}
}

int32 FStreet::AddMesh(AActor* Owner, UStaticMesh* Mesh, bool bShadow)
{
	UInstancedStaticMeshComponent* C = NewObject<UInstancedStaticMeshComponent>(Owner);
	C->SetupAttachment(Owner->GetRootComponent());
	C->SetMobility(EComponentMobility::Movable);
	C->SetStaticMesh(Mesh);
	C->SetCollisionProfileName(TEXT("NoCollision"));
	C->SetCastShadow(bShadow);
	C->RegisterComponent();
	return Meshes.Add(C);
}

/** 形の中心を原点に作ってあるので、足元の位置から半分の高さだけ上げて置く */
void FStreet::Put(int32 Mesh, const FVector& Base, double Yaw, const FVector& Half, float Heavy, double Scale)
{
	FThing T;
	const FQuat Q = OnGround(Base, Yaw);
	T.Home = T.Now = FTransform(Q, Base + Q.GetUpVector() * Half.Z * Scale, FVector(Scale));
	T.Half = Half * Scale; T.Mesh = Mesh; T.Heavy = Heavy;
	T.Index = Meshes[Mesh]->AddInstance(T.Home, true);
	Things.Add(T);
}

void FStreet::Begin(UWorld* World)
{
	FRandomStream Rng(11); // 毎回同じ並び
	AActor* A = World->SpawnActor<AActor>();
	USceneComponent* Root = NewObject<USceneComponent>(A);
	A->SetRootComponent(Root);
	Root->RegisterComponent();

	// 車。前が+X、原点は車の中心
	auto Car = [&](const FLinearColor& Paint, bool bTaxi)
	{
		const FLinearColor Glass(0.02f, 0.04f, 0.06f, 1), Dark(0.02f, 0.02f, 0.02f, 0.2f), Light(0.9f, 0.88f, 0.75f, 2.9f), Tail(0.5f, 0.02f, 0.01f, 2.9f); // 2を足した分は、夜に光る印
		FShape S;
		S.Body({ { 262, -22, 82, 18 }, { 250, -20, 96, 26 }, { 150, -14, 104, 32 }, { -140, -12, 104, 34 }, { -245, -14, 98, 30 }, { -262, -18, 86, 20 } },
			[&](const FVector& P, const FVector& N) { return P.Z < -40 ? Dark : FMath::Abs(P.Y) > 48 && P.Z > -26 && P.Z < 4 && FMath::Abs(N.X) > 0.4 ? (P.X > 0 ? Light : Tail) : Paint; }, 20, 2, 5);
		S.Body({ { 112, 16, 82, 8 }, { 50, 46, 78, 34 }, { -10, 48, 78, 34 }, { -110, 46, 78, 33 }, { -185, 18, 82, 8 } },
			[&](const FVector& P, const FVector& N) { return N.Z > 0.75 ? Paint : Glass; }, 20, 3, 4);
		for (double X : { 160.0, -160.0 }) for (int32 Side : { -1, 1 }) { S.Tube(FVector(X, Side * 78, -44), FVector(X, Side * 108, -44), 38, Dark, -1, 14); S.Tube(FVector(X, Side * 107, -44), FVector(X, Side * 110, -44), 20, FLinearColor(0.4f, 0.4f, 0.42f, 0.7f), -1, 10); }
		if (bTaxi) { S.Box(FVector(-20, 0, 92), FVector(16, 42, 11), Light); }
		return AddMesh(A, S.Make(A), true);
	};
	const int32 Taxi = Car(FLinearColor(0.90f, 0.46f, 0.02f, 0.8f), true);
	const int32 Cars[] = { Car(FLinearColor(0.70f, 0.70f, 0.68f, 0.8f), false), Car(FLinearColor(0.03f, 0.03f, 0.035f, 0.9f), false), Car(FLinearColor(0.05f, 0.12f, 0.32f, 0.85f), false), Car(FLinearColor(0.40f, 0.03f, 0.03f, 0.85f), false), Car(FLinearColor(0.25f, 0.27f, 0.29f, 0.85f), false) };

	// 木を2種類
	auto Tree = [&](const FLinearColor& Leaf)
	{
		FShape S;
		S.Tube(FVector(0, 0, -330), FVector(0, 0, 40), 22, FLinearColor(0.16f, 0.10f, 0.06f, 0), 12, 7);
		for (const FVector4& B : { FVector4(0, 0, 110, 195), FVector4(95, 40, 30, 135), FVector4(-80, 70, 45, 140), FVector4(-20, -100, 20, 135) })
		{
			TArray<FShape::FRing> Rings;
			for (int32 k = 0; k <= 6; ++k) { const double T = PI * k / 6; Rings.Add({ B.X - B.W * FMath::Cos(T), B.Z, FMath::Max(1.0, B.W * FMath::Sin(T)), FMath::Max(1.0, B.W * FMath::Sin(T) * 0.92), B.Y }); }
			S.Body(Rings, [&](const FVector& P, const FVector&) { return Leaf * (0.75f + 0.35f * FMath::Clamp((float)(P.Z + 100) / 380, 0.f, 1.f) + 0.18f * FMath::Frac(FMath::Abs(FMath::Sin(P.X * 12.9 + P.Y * 78.2)) * 437)); }, 10, 1);
		}
		return AddMesh(A, S.Make(A), true);
	};
	const int32 Trees[] = { Tree(FLinearColor(0.13f, 0.27f, 0.07f, 0)), Tree(FLinearColor(0.22f, 0.33f, 0.08f, 0)) };

	FShape L;
	const FLinearColor Iron(0.05f, 0.07f, 0.06f, 0.4f);
	L.Tube(FVector(0, 0, -420), FVector(0, 0, -340), 18, Iron, 12, 8);
	L.Tube(FVector(0, 0, -340), FVector(0, 0, 400), 9, Iron, 6, 8);
	L.Tube(FVector(0, 0, 395), FVector(150, 0, 420), 6, Iron, 6, 6);
	L.Box(FVector(165, 0, 412), FVector(38, 14, 7), FLinearColor(0.85f, 0.70f, 0.42f, 2.3f));
	const int32 Lamp = LampMesh = AddMesh(A, L.Make(A), true);

	FShape M;
	M.Box(FVector::ZeroVector, FVector(50, 50, 50), FLinearColor(0.62f, 0.62f, 0.58f, 0));
	const int32 Mark = AddMesh(A, M.Make(A), false);
	auto Line = [&](double X, double Y, double SizeX, double SizeY)
	{
		const FVector P(X, Y, City::Ground(Y));
		const FQuat Q = OnGround(P, 0);
		Meshes[Mark]->AddInstance(FTransform(Q, P + Q.GetUpVector() * 9, FVector(SizeX / 100, SizeY / 100, 0.04)), true);
	};

	const double Y0 = City::RowY(0) - City::Flat, Y1 = City::RowY(City::Rows - 1) + City::Flat;
	auto Pick = [&](float TaxiRate) { return Rng.FRand() < TaxiRate ? Taxi : Cars[Rng.RandHelper(UE_ARRAY_COUNT(Cars))]; };
	auto Level = [](double X, double Y) { return FVector(X, Y, City::Ground(Y) + 4); };
	auto Crossing = [](double Y) // 横の通りの上か
	{
		for (int32 R = 0; R < City::Rows; ++R) { const double D = FMath::Abs(Y - City::RowY(R)); if (D > Curb - 130 && D < City::Flat + 130) { return true; } }
		return false;
	};
	// 縦の通り
	for (int32 k = 0; k < NumAve; ++k)
	{
		const double X = AveX(k), W = AveHalf(k);
		const bool bBig = k == Mid;
		for (double Y = Y0 + 200; Y < Y1; Y += 400)
		{
			if (Crossing(Y)) { continue; }
			if (bBig) { for (double Lane : { -430.0, 430.0 }) { Line(X + Lane, Y, 14, 170); } Line(X - 14, Y, 10, 400); Line(X + 14, Y, 10, 400); }
			else { Line(X, Y, 12, 170); }
		}
		const TArray<double> Lanes = bBig ? TArray<double>{ -640, -220, 220, 640 } : TArray<double>{ -165, 165 };
		for (double Lane : Lanes) for (double Y = Y0 + Rng.FRandRange(0.f, 500.f); Y < Y1; Y += Rng.FRandRange(640.f, bBig ? 1300.f : 1900.f))
		{
			if (Crossing(Y - 200) || Crossing(Y + 200)) { continue; }
			Put(Pick(bBig ? 0.5f : 0.25f), Level(X + Lane + Rng.FRandRange(-20.f, 20.f), Y), (Lane < 0 ? 90 : -90) + Rng.FRandRange(-3.f, 3.f), CarHalf, 1);
		}
		// 横断歩道
		for (int32 R = 0; R < City::Rows; ++R) for (int32 Side : { -1, 1 })
		{
			for (double Dx = -W + 60; Dx < W; Dx += 90) { Line(X + Dx, City::RowY(R) + Side * (Curb - 110), 45, 170); }
		}
	}
	// 横の通りと、歩道の街灯
	for (int32 R = 0; R < City::Rows; ++R) for (int32 Side : { -1, 1 })
	{
		const double Y = City::RowY(R) + Side * (Curb + City::Flat) / 2;
		for (double X = 700 - City::Wide + Rng.FRandRange(0.f, 500.f); X < City::Wide - 700; X += Rng.FRandRange(640.f, 2100.f))
		{
			bool bCross = false;
			for (int32 k = 0; k < NumAve; ++k) { bCross |= FMath::Abs(X - AveX(k)) < AveHalf(k) + 330; }
			if (!bCross) { Put(Pick(0.35f), Level(X, Y + Rng.FRandRange(-15.f, 15.f)), (Side < 0 ? 0 : 180) + Rng.FRandRange(-3.f, 3.f), CarHalf, 1); }
		}
		for (int32 k = 0; k + 1 < NumAve; ++k)
		{
			const double A0 = AveX(k) + AveHalf(k) + 90, A1 = AveX(k + 1) - AveHalf(k + 1) - 90;
			for (double X : { A0, A1 }) { Put(Lamp, Level(X, City::RowY(R) + Side * (Curb - 40)) + FVector(0, 0, 10), Side * 90, LampHalf, 0.6f); }
		}
	}
	// 坂の植え込みの木。通りの上は避ける。海沿いと、山側の公園にも植える
	auto Plant = [&](double X, double Y)
	{
		for (int32 k = 0; k < NumAve; ++k) { if (FMath::Abs(X - AveX(k)) < AveHalf(k) + 190) { return; } }
		Put(Trees[Rng.RandHelper(2)], FVector(X, Y, City::Ground(Y) - 10), Rng.FRandRange(0.f, 360.f), TreeHalf, 0.45f, Rng.FRandRange(0.8f, 1.25f));
	};
	for (int32 R = 0; R + 1 < City::Rows; ++R) for (double T : { 0.27, 0.73 })
	{
		const double Y = City::RowY(R) + City::Flat + (City::RowGap - 2 * City::Flat) * T;
		for (double X = 500 - City::Wide; X < City::Wide - 500; X += Rng.FRandRange(520.f, 900.f)) { Plant(X, Y + Rng.FRandRange(-90.f, 90.f)); }
	}
	for (int32 i = 0; i < 170; ++i) { const double X = Rng.FRandRange(-1.f, 1.f) * City::Wide, Y = Y1 + FMath::Square(Rng.FRand()) * 7000 + 350; Put(Trees[Rng.RandHelper(2)], FVector(X, Y, City::Ground(Y) - 10), Rng.FRandRange(0.f, 360.f), TreeHalf, 0.45f, Rng.FRandRange(0.8f, 1.4f)); }
	// 街の左右の外側にも木立を作る。街に近いほど濃く
	for (int32 i = 0; i < 420; ++i)
	{
		const double X = (i % 2 ? 1 : -1) * (City::Wide + 500 + FMath::Square(Rng.FRand()) * 14000), Y = Rng.FRandRange((float)City::Quay + 500, (float)Y1 + 6000);
		Put(Trees[Rng.RandHelper(2)], FVector(X, Y, City::Ground(Y) - 10), Rng.FRandRange(0.f, 360.f), TreeHalf, 0.45f, Rng.FRandRange(0.9f, 1.7f));
	}
	// 大通りの歩道の並木
	for (int32 R = 0; R < City::Rows; ++R) for (int32 Side : { -1, 1 }) for (double Dy : { -800.0, -270.0, 270.0, 800.0 })
	{
		const double Y = City::RowY(R) + Dy;
		Put(Trees[Rng.RandHelper(2)], Level(Side * 1010, Y), Rng.FRandRange(0.f, 360.f), TreeHalf, 0.45f, 0.75);
	}
	FirstPark = Things.Num();
	for (int32 i = 0; i < PerPark * MaxParks; ++i) { Put(Trees[i % 2], FVector(0, 0, -50000), 0, TreeHalf, 0.45f); }
	// 夜の地面の明かり。街灯の下と、車の前
	UInstancedStaticMeshComponent* C = Meshes[AddMesh(A, LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")), false)].Get();
	C->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/M_Glow.M_Glow")));
	Pools = C;
	for (FThing& T : Things)
	{
		if (T.Mesh != Lamp && T.Mesh != Taxi && !MakeArrayView(Cars).Contains(T.Mesh)) { continue; }
		T.Pool = C->AddInstance(FTransform::Identity, true);
		SetPool(T, true);
	}
	UE_LOGF(LogTemp, Display, "SMASH street things=%d", Things.Num());
}

void FStreet::SetPool(const FThing& T, bool bOn)
{
	UInstancedStaticMeshComponent* C = Pools.Get();
	if (!C || T.Pool == INDEX_NONE) { return; }
	const bool bLamp = T.Mesh == LampMesh;
	const FQuat Q = T.Home.GetRotation();
	const FVector P = T.Home.GetLocation() + Q.GetUpVector() * (22 - T.Half.Z) + Q.GetForwardVector() * (bLamp ? 165 : 620);
	C->UpdateInstanceTransform(T.Pool, FTransform(Q, P, !bOn ? FVector::ZeroVector : bLamp ? FVector(11, 11, 1) : FVector(8, 3.6, 1)), true, true, true);
}

void FStreet::SetNight(float Lit)
{
	for (auto& M : Meshes) { if (M.IsValid()) { M->SetCustomPrimitiveDataFloat(0, Lit); } }
	if (Pools.IsValid()) { Pools->SetVisibility(Lit > 0); }
}

void FStreet::Reset()
{
	for (FThing& T : Things)
	{
		if (!T.bMoved) { continue; }
		T.Now = T.Home; T.Vel = T.Spin = FVector::ZeroVector; T.bMoving = T.bMoved = false;
		SetPool(T, true);
		if (Meshes[T.Mesh].IsValid()) { Meshes[T.Mesh]->UpdateInstanceTransform(T.Index, T.Now, true, true, true); }
	}
	Moving.Reset();
	Kicked = 0;
}

void FStreet::SetParks(const TArray<FVector>& At)
{
	FRandomStream Rng(At.Num() ? (int32)(At[0].X + At[0].Y * 3) : 1);
	for (int32 i = 0; i < PerPark * MaxParks; ++i)
	{
		FThing& T = Things[FirstPark + i];
		FVector P(0, 0, -50000);
		if (At.IsValidIndex(i / PerPark))
		{
			// 池を避けて、まわりに植える
			const double A = (i % PerPark + Rng.FRandRange(-0.3f, 0.3f)) * 2 * PI / PerPark;
			P = At[i / PerPark] + FVector(FMath::Cos(A) * 1120, FMath::Sin(A) * 820, 10);
		}
		const double Scale = Rng.FRandRange(0.8f, 1.3f);
		T.Half = TreeHalf * Scale;
		T.Home = T.Now = FTransform(FRotator(0, Rng.FRandRange(0.f, 360.f), 0).Quaternion(), P + FVector(0, 0, T.Half.Z), FVector(Scale));
		if (Meshes[T.Mesh].IsValid()) { Meshes[T.Mesh]->UpdateInstanceTransform(T.Index, T.Now, true, true, true); }
	}
}

void FStreet::Clear(const TArray<FBox2D>& Areas)
{
	for (FThing& T : Things)
	{
		bool bHide = false;
		for (const FBox2D& A : Areas) { bHide |= A.IsInside(FVector2D(T.Home.GetLocation())); }
		if (!bHide && !T.bHidden) { continue; }
		T.bHidden = bHide;
		T.Now = T.Home;
		if (bHide) { T.Now.SetLocation(FVector(0, 0, -50000)); }
		SetPool(T, !bHide);
		if (Meshes[T.Mesh].IsValid()) { Meshes[T.Mesh]->UpdateInstanceTransform(T.Index, T.Now, true, true, true); }
	}
}

void FStreet::Kick(const FVector& P, double Radius, double Speed)
{
	for (int32 i = 0; i < Things.Num(); ++i)
	{
		FThing& T = Things[i];
		const FVector D = T.Now.GetLocation() - P;
		if (D.SizeSquared() > Radius * Radius || T.Vel.SizeSquared() > Speed * Speed * 0.3) { continue; }
		const double Fall = 1.15 - D.Size() / Radius;
		T.Vel += (D.GetSafeNormal2D() * FMath::FRandRange(0.4f, 1.f) + FVector(0, 0, FMath::FRandRange(0.5f, 1.f))) * Speed * Fall / FMath::Sqrt(T.Heavy);
		T.Spin += FMath::VRand() * FMath::FRandRange(1.5f, 6.f) * Fall;
		T.Age = 0;
		if (!T.bMoving) { Note(i); T.bMoving = true; Moving.Add(i); Kicked += !T.bMoved; if (!T.bMoved) { SetPool(T, false); } T.bMoved = true; }
	}
}

void FStreet::Note(int32 i)
{
	if (bTape) { Tape.FindOrAdd(i).Spots.Add({ Clock, FVector3f(Things[i].Now.GetLocation()), FQuat4f(Things[i].Now.GetRotation()) }); }
}

void FStreet::ShowTape(double T)
{
	for (auto& K : Tape)
	{
		FThing& X = Things[K.Key];
		FPath& Path = K.Value;
		UInstancedStaticMeshComponent* C = Meshes[X.Mesh].Get();
		if (!C || !Path.Spots.Num()) { continue; }
		const int32 i = Algo::UpperBoundBy(Path.Spots, T, &FSpot::T) - 1;
		const bool bEnd = i < 0 || i + 1 >= Path.Spots.Num();
		if (bEnd && Path.Shown == i) { continue; } // もう動かない
		const FSpot& A = Path.Spots[FMath::Max(0, i)]; const FSpot& B = Path.Spots[FMath::Min(i + 1, Path.Spots.Num() - 1)];
		const float F = i < 0 ? 0 : FMath::Clamp((T - A.T) / FMath::Max(1e-4, B.T - A.T), 0.0, 1.0);
		C->UpdateInstanceTransform(X.Index, FTransform(FQuat(FQuat4f::Slerp(A.Q, B.Q, F)), FVector(FMath::Lerp(A.P, B.P, F)), X.Home.GetScale3D()), true, true, true);
		if ((Path.Shown < 0) != (i < 0) || Path.Shown == -2) { SetPool(X, i < 0); }
		Path.Shown = i;
	}
}

void FStreet::Unstash()
{
	bTape = true;
	for (auto& K : Tape)
	{
		FThing& X = Things[K.Key];
		if (Meshes[X.Mesh].IsValid()) { Meshes[X.Mesh]->UpdateInstanceTransform(X.Index, X.Now, true, true, true); }
		SetPool(X, !X.bMoved);
	}
}

void FStreet::Tick(float Dt)
{
	Dt = FMath::Min(Dt, 1 / 30.f);
	for (int32 m = Moving.Num() - 1; m >= 0; --m)
	{
		FThing& T = Things[Moving[m]];
		UInstancedStaticMeshComponent* C = Meshes[T.Mesh].Get();
		if (!C) { return; }
		T.Age += Dt;
		T.Vel.Z -= 2450 * Dt;
		FVector P = T.Now.GetLocation() + T.Vel * Dt;
		FQuat Q = (FQuat(T.Spin.GetSafeNormal(), T.Spin.Size() * Dt) * T.Now.GetRotation()).GetNormalized();
		auto Reach = [&]() { return FMath::Abs(Q.GetForwardVector().Z) * T.Half.X + FMath::Abs(Q.GetRightVector().Z) * T.Half.Y + FMath::Abs(Q.GetUpVector().Z) * T.Half.Z; };
		const double Floor = City::Surface(P.Y);
		bool bRest = false;
		if (P.Z < Floor + Reach())
		{
			// 地面に触れている間は、一番近い安定した面（車なら屋根か腹か横、木や街灯なら横倒し）へ寝かせる
			const bool bTall = T.Half.Z > T.Half.X;
			const FVector Axis[3] = { Q.GetForwardVector(), Q.GetRightVector(), Q.GetUpVector() };
			int32 Best = bTall ? 0 : 1;
			for (int32 k : { 0, 1, 2 }) { if (k != (bTall ? 2 : 0) && FMath::Abs(Axis[k].Z) > FMath::Abs(Axis[Best].Z)) { Best = k; } }
			const double Slope = (City::Ground(P.Y + 60) - City::Ground(P.Y - 60)) / 120;
			const FVector Up = FVector(0, -Slope, 1).GetSafeNormal() * (Axis[Best].Z < 0 ? -1 : 1);
			const FQuat Flat = (FQuat::FindBetweenNormals(Axis[Best], Up) * Q).GetNormalized();
			Q = FQuat::Slerp(Q, Flat, 1 - FMath::Exp(-7 * Dt)).GetNormalized();
			P.Z = Floor + Reach();
			if (T.Vel.Z < -500) { T.Vel.Z *= -0.28; T.Spin *= 0.6; } else { T.Vel.Z = FMath::Max(0.0, T.Vel.Z); T.Spin *= FMath::Exp(-8 * Dt); }
			const double Drag = FMath::Exp(-3.5 * Dt);
			T.Vel.X *= Drag; T.Vel.Y *= Drag;
			bRest = T.Vel.Size() < 40 && Q.AngularDistance(Flat) < 0.03;
		}
		if (T.Age > 12) { bRest = true; }
		T.Now.SetLocation(P); T.Now.SetRotation(Q);
		C->UpdateInstanceTransform(T.Index, T.Now, true, true, true);
		const FPath* Path = Tape.Find(Moving[m]);
		if (bRest || !Path || Clock - Path->Spots.Last().T > 0.045) { Note(Moving[m]); }
		if (bRest) { T.bMoving = false; T.Vel = T.Spin = FVector::ZeroVector; Moving.RemoveAtSwap(m); }
	}
}
