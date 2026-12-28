#include "SmashGame.h"
#include "City.h"
#include "Shapes.h"
#include "SmashSound.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

// 戦車。無人の遠隔操縦で街を走り、体当たりと砲で壊す。前が+X、足もとが原点。
static const FVector Pivot(-40, 0, 330);       // 砲塔の軸。ヘリの代わりに、ここを「乗り物の位置」として使う
static constexpr double Nose = 480, Wide = 330, Muzzle = 800; // 体当たりを調べる丸の中心と半径、軸から砲口まで

void ASmashPawn::MakeTank()
{
	const FLinearColor Yellow(0.95f, 0.42f, 0.03f, 0.75f), White(0.85f, 0.84f, 0.80f, 0.7f), Dark(0.035f, 0.04f, 0.05f, 0.45f), Metal(0.30f, 0.31f, 0.33f, 0.6f), Red(0.75f, 0.05f, 0.03f, 0.7f), Lamp(1, 0.85f, 0.55f, 2.9f), Tail(1, 0.08f, 0.04f, 2.9f);
	FShape B;
	// 車体。前は斜めに切れている
	B.Body({ { 470, 150, 150, 12 }, { 380, 165, 172, 62 }, { 250, 178, 176, 84 }, { -380, 182, 176, 88 }, { -455, 182, 168, 62 }, { -458, 182, 20, 10 } },
		[&](const FVector& P, const FVector& N) { return N.X < -0.9 ? Dark : P.Z > 250 && P.X < -190 && FMath::Fmod(FMath::Abs(P.X), 40.0) < 20 ? Dark : Yellow; }, 36, 5, 7);
	for (int32 Side : { -1, 1 })
	{
		// 履帯と車輪
		const double In = Side * 180, Out = Side * 318, Rim = Side * 326;
		B.Box(FVector(0, Side * 249, 92), FVector(385, 69, 84), Dark);
		for (double X : { 385.0, -385.0 }) { B.Tube(FVector(X, In, 92), FVector(X, Out, 92), 84, Dark, -1, 22); B.Tube(FVector(X, In, 92), FVector(X, Rim, 92), 52, Metal, -1, 18); }
		for (int32 k = -2; k <= 2; ++k) { B.Tube(FVector(k * 145, In, 74), FVector(k * 145, Rim, 74), 60, Metal, -1, 18); B.Tube(FVector(k * 145, In, 74), FVector(k * 145, Rim + Side * 5, 74), 22, Yellow, -1, 12); }
		for (int32 k = -9; k <= 9; ++k) for (double Z : { 178.0, 6.0 }) { B.Box(FVector(k * 42, Side * 249, Z), FVector(13, 72, 7), Metal); }
		B.Box(FVector(-10, Side * 252, 197), FVector(455, 80, 8), Yellow);
		B.Box(FVector(-10, Side * 333, 180), FVector(455, 5, 22), White);
		// 前の明かり、後ろの明かり、排気管
		B.Tube(FVector(395, Side * 125, 232), FVector(438, Side * 125, 224), 24, Metal, -1, 14); B.Tube(FVector(437, Side * 125, 224), FVector(442, Side * 125, 223), 20, Lamp, -1, 14);
		B.Box(FVector(-468, Side * 135, 205), FVector(8, 32, 12), Tail);
		B.Tube(FVector(-300, Side * 205, 225), FVector(-520, Side * 205, 262), 20, Metal, 24, 12); B.Tube(FVector(-515, Side * 205, 261), FVector(-523, Side * 205, 263), 17, Dark, -1, 12);
		// 体当たり用の板を支える腕
		B.Tube(FVector(370, Side * 215, 110), FVector(540, Side * 215, 110), 22, Metal);
	}
	// 体当たり用の板。赤と白のしま
	for (int32 k = 0; k < 9; ++k)
	{
		const double Y = (k - 4) * 80;
		for (int32 j = 0; j < 4; ++j) { B.Box(FVector(548 + FMath::Square(j - 1.2) * 9, Y, 52 + j * 62), FVector(16, 40, 33), (k + j) % 2 ? White : Red); }
	}

	FShape T; // 砲塔
	T.Body({ { 205, 2, 96, 26 }, { 150, 8, 146, 56 }, { 30, 14, 172, 72 }, { -130, 16, 168, 70 }, { -225, 16, 132, 50 }, { -228, 16, 20, 10 } },
		[&](const FVector& P, const FVector& N) { return N.X < -0.9 ? Dark : FMath::Abs(P.Y) > 60 && FMath::Abs(P.Y) < 92 && P.Z > 40 ? White : Yellow; }, 36, 5, 5);
	T.Tube(FVector(-60, 62, 80), FVector(-60, 62, 108), 52, Metal, -1, 20); T.Tube(FVector(-60, 62, 106), FVector(-60, 62, 116), 44, Yellow, -1, 20);
	T.Box(FVector(60, -70, 100), FVector(36, 30, 24), Dark); T.Box(FVector(97, -70, 102), FVector(3, 20, 13), Lamp);
	T.Tube(FVector(-190, -95, 60), FVector(-215, -95, 420), 4, Metal, 2, 6); T.Tube(FVector(-215, -95, 420), FVector(-215, -95, 436), 9, Red, -1, 8);
	T.Box(FVector(-262, 0, 14), FVector(38, 115, 34), Metal);
	FShape G; // 砲身
	G.Box(FVector(195, 0, 0), FVector(40, 62, 48), Dark);
	G.Tube(FVector(200, 0, 0), FVector(740, 0, 0), 31, Yellow, 26, 18);
	G.Tube(FVector(420, 0, 0), FVector(520, 0, 0), 40, White, -1, 18);
	G.Tube(FVector(700, 0, 0), FVector(790, 0, 0), 46, Dark, -1, 18); G.Tube(FVector(789, 0, 0), FVector(792, 0, 0), 24, FLinearColor(0, 0, 0, 0.2f), -1, 14);
	FShape S; // 砲弾
	S.Body({ { 150, 0, 3, 3 }, { 90, 0, 24, 24 }, { 20, 0, 36, 36 }, { -90, 0, 38, 38 }, { -100, 0, 30, 30 } }, [&](const FVector& P, const FVector&) { return P.X > 25 ? Red : P.X < -60 ? Yellow : Metal; }, 18, 4);
	ShellMesh = S.Make(this);

	TankBody = GetWorld()->SpawnActor<AActor>();
	auto Part = [&](USceneComponent* To, const FShape& Shape, const FVector& P)
	{
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(TankBody);
		if (To) { C->SetupAttachment(To); } else { TankBody->SetRootComponent(C); }
		C->SetMobility(EComponentMobility::Movable);
		C->SetStaticMesh(Shape.Make(this));
		C->SetCollisionProfileName(TEXT("NoCollision"));
		C->SetRelativeLocation(P);
		C->RegisterComponent();
		return C;
	};
	USceneComponent* Root = Part(nullptr, B, FVector::ZeroVector);
	Turret = Part(Root, T, Pivot);
	Barrel = Part(Turret, G, FVector::ZeroVector);
	TankLamp = NewObject<UPointLightComponent>(TankBody);
	TankLamp->SetupAttachment(Root);
	TankLamp->bUseInverseSquaredFalloff = false; TankLamp->LightFalloffExponent = 1.5f;
	TankLamp->SetIntensity(5); TankLamp->SetAttenuationRadius(2600); TankLamp->SetLightColor(FLinearColor(1, 0.86f, 0.66f)); TankLamp->SetCastShadows(false);
	TankLamp->SetRelativeLocation(FVector(900, 0, 700));
	TankLamp->RegisterComponent();
	TankBody->SetActorHiddenInGame(true);
}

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

void ASmashPawn::PoseTank(const FVector& At, const FRotator& Gun, const FQuat& Hull)
{
	TankBody->SetActorLocationAndRotation(At - Hull.RotateVector(Pivot), Hull);
	const FRotator R = Hull.UnrotateVector(Gun.Vector()).Rotation();
	Turret->SetRelativeRotation(FRotator(0, R.Yaw, 0));
	Barrel->SetRelativeRotation(FRotator(R.Pitch, 0, 0));
	Barrel->SetRelativeLocation(FRotator(R.Pitch, 0, 0).Vector() * -110 * Drive.Kick);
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
	HeliPos = D.Pos + Hull.RotateVector(Pivot);
	HeliVel = Fwd * D.Speed * D.Drag;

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
	D.CamYaw = FRotator::NormalizeAxis(D.CamYaw + FMath::FindDeltaAngleDegrees(D.CamYaw, D.Yaw) * (1 - FMath::Exp(-5.0 * Dt)));
	RingZoom = FMath::Lerp(RingZoom, TRingZoom, 1 - FMath::Exp(-5 * Real));
	const double Zoom = RingZoom;
	Aim = FRotator(FMath::Clamp(FMath::Lerp(-9.0, -27.0, Zoom) + LookOff.Pitch, -75.0, 40.0), D.CamYaw + LookOff.Yaw, 0);
	const double Back = FMath::Lerp(2300.0, 6200.0, Zoom);
	D.CamZ = D.CamZ < -1e5 ? D.Pos.Z : D.CamZ + (D.Pos.Z - D.CamZ) * (1 - FMath::Exp(-3 * Real)); // 瓦礫を乗り越えても、画面は細かく上下させない
	const FVector Center = FVector(D.Pos.X, D.Pos.Y, D.CamZ + 330) + FRotationMatrix(Aim).GetScaledAxis(EAxis::Z) * Back * 0.17;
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
