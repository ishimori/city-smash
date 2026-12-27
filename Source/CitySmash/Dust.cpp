#include "Dust.h"
#include "City.h"
#include "Algo/BinarySearch.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

void FDust::Begin(UWorld* World)
{
	AActor* A = World->SpawnActor<AActor>();
	UInstancedStaticMeshComponent* C = NewObject<UInstancedStaticMeshComponent>(A);
	A->SetRootComponent(C);
	C->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")));
	C->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/M_Dust.M_Dust")));
	C->SetCollisionProfileName(TEXT("NoCollision"));
	C->SetCastShadow(false);
	C->SetNumCustomDataFloats(4);
	C->RegisterComponent();
	TArray<FTransform> Empty; Empty.Init(FTransform(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector), Max);
	C->AddInstances(Empty, false, true);
	Mesh = C;
}

void FDust::Add(const FVector& Pos, const FVector& Vel, float Size, float Grow, float Life, float Amount, float Bright, float Hot)
{
	if (Puffs.Num() >= (Hot > 0 ? Max : 400)) { return; }
	FPuff P{ Pos, Vel, Size, Grow, Life * FMath::FRandRange(0.75f, 1.25f), Amount, Bright * FMath::FRandRange(0.88f, 1.08f), Hot };
	P.Roll = FMath::FRandRange(-25.f, 25.f); P.Spin = FMath::FRandRange(-5.f, 5.f); P.Seed = FMath::FRandRange(0.f, 60.f);
	Puffs.Add(P);
	if (bTape) { Tape.Add({ Clock, P }); }
}

void FDust::Spark(const FVector& Pos, const FVector& Vel, float Life)
{
	if (Puffs.Num() >= Max) { return; }
	FPuff P{ Pos, Vel, 55, 0, Life * FMath::FRandRange(0.6f, 1.3f), 1, 1, 1 };
	P.Seed = -1; P.bSpark = true;
	Puffs.Add(P);
	if (bTape) { Tape.Add({ Clock, P }); }
}

bool FDust::Step(FPuff& P, float Dt)
{
	P.Age += Dt;
	if (P.Age > P.Life) { return false; }
	P.Vel *= FMath::Exp((P.bSpark ? -0.6f : -1.1f) * Dt);
	if (P.bSpark) { P.Vel.Z -= 2000 * Dt; P.Pos += P.Vel * Dt; }
	else { P.Pos += (P.Vel + FVector(-60, -40, 45)) * Dt; } // ゆるい風
	P.Roll += P.Spin * Dt;
	P.Pos.Z = FMath::Max(P.Pos.Z, City::Surface(P.Pos.Y) + 200);
	return true;
}

void FDust::ShowTape(double T)
{
	Puffs.Reset();
	AddTape(T - 14, T); // 一番長く残る煙より前から
}

void FDust::AddTape(double From, double To)
{
	for (int32 i = Algo::UpperBoundBy(Tape, From, &FNote::T); i < Tape.Num() && Tape[i].T <= To && Puffs.Num() < Max; ++i)
	{
		FPuff P = Tape[i].Puff;
		bool bAlive = true;
		for (double Left = To - Tape[i].T; Left > 0 && bAlive; Left -= 0.04) { bAlive = Step(P, FMath::Min(Left, 0.04)); }
		if (bAlive) { Puffs.Add(P); }
	}
}

void FDust::Tick(float Dt, const FVector& Eye, const FRotator& View)
{
	UInstancedStaticMeshComponent* C = Mesh.Get();
	if (!C) { return; }
	for (int32 i = Puffs.Num() - 1; i >= 0; --i)
	{
		FPuff& P = Puffs[i];
		if (!Step(P, Dt)) { Puffs.RemoveAtSwap(i); continue; }
		P.Far = FVector::Dist(P.Pos, Eye);
	}
	Puffs.Sort([](const FPuff& A, const FPuff& B) { return A.Far > B.Far; }); // 奥から順に重ねる
	const FVector Look = View.Vector(), Right = FRotationMatrix(FRotator(0, View.Yaw, 0)).GetScaledAxis(EAxis::Y);
	TArray<FTransform> T; T.Init(FTransform(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector), Max);
	for (int32 i = 0; i < Max; ++i)
	{
		float Data[4] = { 0, 0, 1, 0 };
		if (Puffs.IsValidIndex(i))
		{
			const FPuff& P = Puffs[i];
			const float Size = P.Size + P.Grow * (1 - FMath::Exp(-0.75f * P.Age));
			// 板の表をカメラへ向ける。板の下側が模様の下（影の側）になる
			const FVector X = FQuat(Look, FMath::DegreesToRadians(P.Roll)).RotateVector(Right);
			T[i] = FTransform(FRotationMatrix::MakeFromZX(-Look, X).ToQuat(), P.Pos, FVector(Size / 100));
			const float K = P.Age / P.Life;
			if (P.bSpark)
			{
				// 飛ぶ向きへ細長く引き伸ばす
				const FVector Along = P.Vel.GetSafeNormal(), To = (Eye - P.Pos).GetSafeNormal();
				T[i] = FTransform(FRotationMatrix::MakeFromXZ(Along, To).ToQuat(), P.Pos, FVector(0.8 + P.Vel.Size() / 700, 0.45, 1));
				Data[0] = 1 - K * K; Data[1] = -1; Data[3] = 1;
				C->SetCustomData(i, MakeArrayView(Data, 4), false);
				continue;
			}
			// 目の前の煙は薄くして、画面をふさがないようにする
			Data[0] = P.Amount * FMath::Min(1.f, P.Age / (P.Hot > 0 ? 0.04f : 0.25f)) * FMath::Square(1 - K) * FMath::Clamp((P.Far - 1500) / 3500, 0.f, 1.f);
			Data[1] = P.Seed; Data[2] = P.Bright * Light; Data[3] = P.Hot > 0 ? FMath::Clamp(1 - P.Age / P.Hot, 0.f, 1.f) : 0;
		}
		C->SetCustomData(i, MakeArrayView(Data, 4), false);
	}
	C->BatchUpdateInstancesTransforms(0, T, true, true, true);
}
