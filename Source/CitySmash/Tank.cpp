#include "SmashGame.h"
#include "City.h"
#include "SmashSound.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

// 戦車。無人の遠隔操縦で街を走り、体当たりと砲で壊す。形は TankModel.cpp。前が+X、足もとが原点。
static constexpr double Nose = 480, Wide = 330, Muzzle = 1040; // 体当たりを調べる丸の中心と半径、軸から砲口まで

/** 広い通りの、海側の端に置く。目の前に街が伸びている */
void ASmashPawn::PlaceTank()
{
	Drive = FDrive();
	Drive.Pos = FVector(0, City::Quay + 1000, City::Ground(City::Quay + 1000));
	Drive.bPlaced = true;
	FString S; // 確認用：X:Y:向き
	if (FParse::Value(FCommandLine::Get(), TEXT("-TankAt="), S))
	{
		TArray<FString> P; S.ParseIntoArray(P, TEXT(":"));
		if (P.Num() == 3) { Drive.Pos = FVector(FCString::Atod(*P[0]), FCString::Atod(*P[1]), City::Ground(FCString::Atod(*P[1]))); Drive.Yaw = FCString::Atod(*P[2]); }
	}
}

void ASmashPawn::ShowRide(bool bInTank)
{
	Heli->SetActorHiddenInGame(bInTank);
	TankBody->SetActorHiddenInGame(!bInTank && !Drive.bPlaced); // 降りた戦車は、止めた所に残る
}

void ASmashPawn::SeeThrough(bool bOn)
{
	if (bOn && !CutPaint) { CutPaint = UMaterialInstanceDynamic::Create(LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/M_BuildingCut.M_BuildingCut")), this); }
	UMaterialInterface* M = bOn ? CutPaint.Get() : nullptr;
	for (UInstancedStaticMeshComponent* C : Shells) { C->SetMaterial(0, M); }
	for (ATower* X : Towers) { X->Skin(M); }
}

void ASmashPawn::FireTank(const FVector& Target)
{
	FVector To = (Target - HeliPos).GetSafeNormal();
	To.Z = FMath::Clamp(To.Z, -0.2, 0.95); To.Normalize();
	HeliRot = To.Rotation();
	Fire(HeliPos + To * Muzzle, To);
}

/** 砲口の炎と煙、砲身の跳ね返り */
void ASmashPawn::MuzzleBlast(const FVector& P, const FVector& Dir)
{
	Drive.Kick = 1;
	const FVector Push = Drive.Hull.UnrotateVector(Dir); // 車体が、撃った向きと反対へのけぞる
	Drive.RockVel += FVector2D(Push.X * 30, Push.Y * -26);
	for (int32 i = 0; i < 9; ++i) { Dust.Add(P + Dir * 60 * i, Dir * FMath::FRandRange(500.f, 2600.f) + FMath::VRand() * 350, 130, FMath::FRandRange(300.f, 560.f), 0.55f, 0.9f, 0.6f, FMath::FRandRange(0.4f, 0.9f)); }
	for (int32 i = 0; i < 7; ++i) { Dust.Add(P, Dir * FMath::FRandRange(200.f, 900.f) + FMath::VRand() * 420, 200, FMath::FRandRange(500.f, 900.f), 1.7f, 0.5f * Tuning.Dust, 1.1f); }
	for (int32 i = 0; i < 10; ++i) { Dust.Spark(P, Dir * FMath::FRandRange(1500.f, 4200.f) + FMath::VRand() * 700, 0.4f); }
	Sound->Play(ESmash::Boom, Tuning.Volume * 0.35f, 5000);
}

/** 進んだ先でビルに触れていたら、押し倒す。弾が切れていて進めないときは false */
bool ASmashPawn::Ram(const FVector& Next, const FVector& Way)
{
	const FVector Probe[] = { Next + Way * Nose + FVector(0, 0, 200), Next + FVector(0, 0, 200) };
	for (ATower* X : Towers)
	{
		if (FVector::DistSquared2D(X->GetActorLocation(), Next) > FMath::Square(4500.0)) { continue; }
		TArray<FBox> Boxes; X->StandBoxes(Boxes, 0);
		for (const FBox& B : Boxes)
		{
			const FVector* Hit = nullptr;
			for (const FVector& P : Probe) { if (B.ComputeSquaredDistanceToPoint(P) < Wide * Wide) { Hit = &P; break; } }
			if (!Hit) { continue; }
			const bool bWhole = X->IsWhole();
			if (bWhole && !Board.Ram()) { return false; }
			const FVector At = B.GetClosestPointTo(*Hit);
			if (!X->Bump(At, Way)) { break; } // さっき押したばかり
			Drive.Drag = FMath::Min(Drive.Drag, bWhole ? 0.42 : 0.7);
			Drive.RockVel.X -= (bWhole ? 26 : 9) * FMath::Sign(Drive.Speed); // 前へつんのめる
			if (bWhole)
			{
				Replay.Shot();
				X->bShot = true; // 「巻き込み」には数えない
				Announce(FString::Printf(TEXT("体当たり！　%d 棟目"), ++Drive.Rams));
				UE_LOGF(LogTemp, Display, "SMASH ram t=%.2f at=(%.0f,%.0f) speed=%.0f floors=%.0f", AutoTime, At.X, At.Y, Drive.Speed, X->Height() / 350);
				Sound->Play(ESmash::Thud, Tuning.Volume);
				Sound->Play(ESmash::Crunch, Tuning.Volume * 0.7f);
				for (int32 i = 0; i < 22; ++i) { Dust.Spark(At, (FMath::VRand() - Way * 0.7 + FVector(0, 0, 0.5)) * FMath::FRandRange(900.f, 3200.f), 0.7f); }
			}
			Street.Kick(At, 1500, 2600);
			for (int32 i = 0; i < (bWhole ? 8 : 3); ++i)
			{
				const FVector Side = (FVector::UpVector ^ Way) * (i % 2 ? 1 : -1);
				Dust.Add(At + FMath::VRand() * 250, Side * FMath::FRandRange(300.f, 1300.f) - Way * 200 + FVector(0, 0, FMath::FRandRange(50.f, 500.f)), 350, FMath::FRandRange(700.f, 1300.f), 3.2f, 0.6f * Tuning.Dust);
			}
			break;
		}
	}
	return true;
}

FVector2D ASmashPawn::SteerTank(APlayerController* PC, float Real)
{
	const FVector2D Mouse = AimByMouse(PC);
	auto Down = [&](const FKey& A, const FKey& B) { return PC->IsInputKeyDown(A) || PC->IsInputKeyDown(B); };
	auto Hit = [&](const FKey& A, const FKey& B) { return PC->WasInputKeyJustPressed(A) || PC->WasInputKeyJustPressed(B); };
	const bool bRight = Down(EKeys::Right, EKeys::D), bLeft = Down(EKeys::Left, EKeys::A), bUp = Down(EKeys::Up, EKeys::W), bDown = Down(EKeys::Down, EKeys::S);
	FVector2D Push;
	Push.X = (bRight ? 1 : 0) - (bLeft ? 1 : 0); // 曲がるのは押している間だけ
	Push.Y = Forth.Step(bUp, bDown, Hit(EKeys::Up, EKeys::W), Hit(EKeys::Down, EKeys::S), Drive.Moved > Tuning.TankSpeed * 0.15, Real, Tuning.Glide);
	if (bUp != bDown && Push.Y != 0) { Forth.Power = Push.Y = bUp ? 1 : -1; } // 軽く押すだけでも、一番速く走る
	const FVector2D Lean = LeanByMouse(PC, Mouse);
	if (bStick)
	{
		if (!bRight && !bLeft) { Push.X = Lean.X; }
		if (!bUp && !bDown) { Forth.Set(Push.Y = Lean.Y); }
	}
	return Push;
}

void ASmashPawn::TickTank(APlayerController* PC, float Real)
{
	FDrive& D = Drive;
	const FVector2D Push = PC ? SteerTank(PC, Real) : FVector2D::ZeroVector;
	const double Dt = FMath::Min(Real, 0.05f) * FMath::Lerp(1.f, Slow, 0.5f); // スロー中は、少しだけ遅くなる
	auto Ease = [Dt](double& Now, double Want, double Rate) { Now += (Want - Now) * (1 - FMath::Exp(-Rate * Dt)); if (Want == 0 && FMath::Abs(Now) < 0.05) { Now = 0; } };

	// 走る・曲がる
	Ease(D.Turn, Push.X * Tuning.TankTurn, 7);
	const double Turn = D.Turn * Dt;
	D.Yaw = FRotator::NormalizeAxis(D.Yaw + Turn);
	Ease(D.Speed, Push.Y * Tuning.TankSpeed * (Push.Y < 0 ? 0.6 : 1), Push.Y == 0 ? 4.5 : 2.2);
	Ease(D.Drag, 1, 1.7);
	const FVector Fwd = FRotator(0, D.Yaw, 0).Vector(), Way = Fwd * (D.Speed < 0 ? -1 : 1);
	FVector Next = D.Pos + Fwd * D.Speed * D.Drag * Dt;
	Next.X = FMath::Clamp(Next.X, -City::Wide - 1500, City::Wide + 1500);
	Next.Y = FMath::Clamp(Next.Y, City::Quay + 650, City::RowY(City::Rows - 1) + 5000);
	if (D.Speed != 0 && !Ram(Next, Way)) { D.Speed = 0; Forth.Set(0); Next = D.Pos; }
	const double Went = FVector::Dist2D(Next, D.Pos);
	D.Moved = Dt > 0 ? Went / Dt : 0;
	D.Pos.X = Next.X; D.Pos.Y = Next.Y;

	// 坂と瓦礫に合わせて、車体を上げ下げして傾ける
	const FVector Side = FVector::UpVector ^ Fwd;
	auto Floor = [&](const FVector& Off) { const FVector P = D.Pos + Off; return City::Ground(P.Y) + 12 + FMath::Min(City::Rubble(P.X, P.Y) * 0.7, 420.0); };
	const double F = Floor(Fwd * 380), B = Floor(Fwd * -380), L = Floor(Side * -250), R = Floor(Side * 250), M = Floor(FVector::ZeroVector);
	Ease(D.Pos.Z, FMath::Max(M, (F + B + L + R) / 4), 9);
	const FVector Up = (FVector((F - B) / 760 * -1, (R - L) / 500 * -1, 1)).GetSafeNormal();
	const FQuat Flat = FRotator(0, D.Yaw, 0).Quaternion();
	D.Lie = FQuat::Slerp(D.Lie, FQuat::FindBetweenNormals(FVector::UpVector, Up), 1 - FMath::Exp(-6 * Dt)).GetNormalized();
	const FQuat Hull = Flat * D.Lie;
	HeliPos = D.Pos + Hull.RotateVector(TankPivot);
	HeliVel = Fwd * D.Speed * D.Drag;
	// 車体のばね。走り出すと鼻が上がり、止まると下がる
	const double Pull = Dt > 0 ? FMath::Clamp((D.Speed - D.Before) / Dt / 3000, -1.5, 1.5) : 0;
	D.Before = D.Speed;
	D.RockVel += (FVector2D(Pull * 2.0, D.Turn * D.Speed / 60000) * 70 - D.Rock * 70 - D.RockVel * 7) * Dt;
	D.Rock += D.RockVel * Dt;
	D.Rock.X = FMath::Clamp(D.Rock.X, -4.0, 4.0); D.Rock.Y = FMath::Clamp(D.Rock.Y, -4.0, 4.0);
	// 排気管の煙。止まっていても薄く出て、走り出しは濃くなる
	D.Smoke -= Dt * (1 + 2.5 * FMath::Abs(D.Speed) / Tuning.TankSpeed);
	if (D.Smoke < 0)
	{
		D.Smoke = 0.16;
		for (int32 k : { -1, 1 }) { Dust.Add(D.Pos + Hull.RotateVector(FVector(-600, k * 216, 398)), HeliVel * 0.35 - Fwd * 260 + FVector(0, 0, 190) + FMath::VRand() * 40, 34, FMath::FRandRange(110.f, 170.f), 0.9f, 0.16f + 0.2f * FMath::Clamp(Pull, 0.0, 1.0), 0.45f); }
	}

	// 通り道の車や木をはね飛ばし、後ろに砂ぼこりを上げる
	D.Trail += Went;
	if (D.Trail > 260)
	{
		D.Trail = 0;
		Street.Kick(D.Pos + Way * 420 + FVector(0, 0, 60), 620, 2100);
		for (int32 k : { -1, 1 }) { Dust.Add(D.Pos - Way * 430 + Side * k * 250 + FVector(0, 0, 60), Way * -300 + FMath::VRand() * 120 + FVector(0, 0, 120), 130, FMath::FRandRange(260.f, 420.f), 1.5f, 0.34f * Tuning.Dust); }
	}

	// 視点。戦車の後ろから、戦車の向きを見る。向きが変わるのは、曲がるキーを押したときと、見回したときだけ
	if (!bPressed) { LookOff.Yaw *= FMath::Exp(-FMath::Abs(Turn) / 25); }
	D.CamYaw = FRotator::NormalizeAxis(D.CamYaw + FMath::FindDeltaAngleDegrees(D.CamYaw, D.Yaw) * (1 - FMath::Exp(-FMath::Lerp(5.0, 1.0, (double)RingZoom) * Dt)));
	RingZoom = FMath::Lerp(RingZoom, TRingZoom, 1 - FMath::Exp(-5 * Real));
	const double Zoom = RingZoom;
	Aim = FRotator(FMath::Clamp(FMath::Lerp(-12.0, -60.0, Zoom) + LookOff.Pitch, -75.0, 40.0), D.CamYaw + LookOff.Yaw, 0);
	double Back = 2500 + 15000 * Zoom + 12000 * Zoom * Zoom;
	static const FString View = [] { FString S; FParse::Value(FCommandLine::Get(), TEXT("-TankView="), S); return S; }(); // 確認用：距離:見下ろす角度:回り込む角度
	if (!View.IsEmpty()) { TArray<FString> P; View.ParseIntoArray(P, TEXT(":")); if (P.Num() == 3) { Back = FCString::Atod(*P[0]); Aim = FRotator(FCString::Atod(*P[1]), D.CamYaw + FCString::Atod(*P[2]), 0); } }
	D.CamZ = D.CamZ < -1e5 ? D.Pos.Z : D.CamZ + (D.Pos.Z - D.CamZ) * (1 - FMath::Exp(-3 * Real)); // 瓦礫を乗り越えても、画面は細かく上下させない
	const FVector Center = FVector(D.Pos.X, D.Pos.Y, D.CamZ + 330) + FRotationMatrix(Aim).GetScaledAxis(EAxis::Z) * Back * 0.13;
	FVector Cam = Center - Aim.Vector() * Back;
	Cam.Z = FMath::Max(Cam.Z, City::Ground(Cam.Y) + 250 + City::Rubble(Cam.X, Cam.Y));
	PlaceCamera(Cam, Aim, Real);
	if (CutPaint) { CutPaint->SetVectorParameterValue(TEXT("Eye"), FLinearColor(Cam)); CutPaint->SetVectorParameterValue(TEXT("Aim"), FLinearColor(D.Pos + FVector(0, 0, 330))); }

	// 砲塔は、いつもカーソルの先を向く
	FVector At, Look, Target;
	if (PC && PC->DeprojectScreenPositionToWorld(LastMouse.X, LastMouse.Y, At, Look))
	{
		Pick(Cam + Look * FVector::Dist(Cam, HeliPos) * 0.9, Look, Target); // 透けている壁は狙わない
		FVector To = (Target - HeliPos).GetSafeNormal();
		To.Z = FMath::Clamp(To.Z, -0.2, 0.95);
		HeliRot = FMath::RInterpTo(HeliRot, To.Rotation(), Real, 9);
	}
	D.Kick = FMath::Max(0.0, D.Kick - Dt * 2.6);
	PoseTank(HeliPos, HeliRot, Hull);
	D.Hull = Hull;
}
