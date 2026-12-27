#include "SmashGame.h"
#include "SmashSound.h"
#include "AudioDevice.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Styling/CoreStyle.h"
#include "UnrealClient.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

static const FVector Focus(0, 0, 3700);

ASmashGameMode::ASmashGameMode() { DefaultPawnClass = ASmashPawn::StaticClass(); }

void ASmashGameMode::StartPlay()
{
	Super::StartPlay();
	UWorld* W = GetWorld();
	ADirectionalLight* Sun = W->SpawnActor<ADirectionalLight>(FVector(0, 0, 20000), FRotator(-38, -110, 0));
	Sun->SetMobility(EComponentMobility::Movable);
	if (UDirectionalLightComponent* L = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
	{
		L->SetIntensity(6);
		L->SetAtmosphereSunLight(true);
		L->SetDynamicShadowDistanceMovableLight(40000);
	}
	AActor* Sky = W->SpawnActor<AActor>();
	USkyAtmosphereComponent* Atmos = NewObject<USkyAtmosphereComponent>(Sky);
	Sky->SetRootComponent(Atmos);
	Atmos->RegisterComponent();
	ASkyLight* Fill = W->SpawnActor<ASkyLight>();
	Fill->GetLightComponent()->SetMobility(EComponentMobility::Movable);
	Fill->GetLightComponent()->bRealTimeCapture = true;
	Fill->GetLightComponent()->SetIntensity(0.9f);
	Fill->GetLightComponent()->SetLightColor(FLinearColor(1.0f, 0.82f, 0.62f));
	Fill->GetLightComponent()->MarkRenderStateDirty();
}

ASmashPawn::ASmashPawn()
{
	PrimaryActorTick.bCanEverTick = true;
	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	RootComponent = Camera;
	Sound = CreateDefaultSubobject<USmashSound>(TEXT("Sound"));
	Camera->SetFieldOfView(55);
	Camera->PostProcessSettings.bOverride_AutoExposureMethod = true;
	Camera->PostProcessSettings.AutoExposureMethod = AEM_Manual;
	Camera->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Camera->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
	Camera->PostProcessSettings.bOverride_AutoExposureBias = true;
	Camera->PostProcessSettings.AutoExposureBias = 0;
}

AActor* ASmashPawn::SpawnShape(const TCHAR* Mesh, const FVector& Pos, const FVector& Scale, const FLinearColor& Color, bool bCollide)
{
	AStaticMeshActor* A = GetWorld()->SpawnActor<AStaticMeshActor>(Pos, FRotator::ZeroRotator);
	UStaticMeshComponent* C = A->GetStaticMeshComponent();
	C->SetMobility(EComponentMobility::Movable);
	C->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, Mesh));
	UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")), A);
	M->SetVectorParameterValue(TEXT("Color"), Color);
	C->SetMaterial(0, M);
	C->SetCollisionProfileName(bCollide ? TEXT("BlockAll") : TEXT("NoCollision"));
	A->SetActorScale3D(Scale);
	return A;
}

void ASmashPawn::BeginPlay()
{
	Super::BeginPlay();
	Keep.Add(SpawnShape(TEXT("/Engine/BasicShapes/Cube.Cube"), FVector(0, 0, -500), FVector(40000, 40000, 10), FLinearColor(0.30f, 0.36f, 0.30f), true));
	// 大きさの目安になる広場
	Keep.Add(SpawnShape(TEXT("/Engine/BasicShapes/Cube.Cube"), FVector(0, 0, -8), FVector(60, 60, 0.2f), FLinearColor(0.42f, 0.42f, 0.42f), false));
	MakeHeli();
	ResetTower();

	if (GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->AddViewportWidgetContent(
			SNew(SBox).HAlign(HAlign_Left).VAlign(VAlign_Bottom).Padding(24)
			[
				SAssignNew(Hint, STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 15))
				.ShadowOffset(FVector2D(1, 1))
			]);
		GEngine->GameViewport->AddViewportWidgetContent(
			SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center).Visibility(EVisibility::HitTestInvisible)
			[
				SAssignNew(Reticle, STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 40))
				.ShadowOffset(FVector2D(1, 1))
				.ColorAndOpacity(FLinearColor(1, 0.25f, 0.1f))
				.Text(FText::FromString(TEXT("＋")))
			]);
	}
	const TCHAR* Cmd = FCommandLine::Get();
	FString S;
	if (FParse::Value(Cmd, TEXT("-Keys="), S, false))
	{
		bAuto = true;
		TArray<FString> Items; S.ParseIntoArray(Items, TEXT(";"));
		for (const FString& I : Items)
		{
			TArray<FString> P; I.ParseIntoArray(P, TEXT(","));
			if (P.Num() == 3) { AutoKeys.Add({ FCString::Atof(*P[0]), FKey(*P[1]), FCString::Atof(*P[2]) }); }
		}
	}
	if (FParse::Value(Cmd, TEXT("-Auto="), S, false))
	{
		bAuto = true;
		TArray<FString> Items; S.ParseIntoArray(Items, TEXT(";"));
		for (const FString& I : Items)
		{
			TArray<FString> P; I.ParseIntoArray(P, TEXT(","));
			if (P.Num() == 3) { AutoFire.Add({ FCString::Atof(*P[0]), FCString::Atof(*P[1]), FCString::Atof(*P[2]) }); }
		}
	}
	if (FParse::Value(Cmd, TEXT("-Shots="), S, false))
	{
		TArray<FString> P; S.ParseIntoArray(P, TEXT(","));
		for (const FString& I : P) { AutoShots.Add(FCString::Atof(*I)); }
	}
	FParse::Value(Cmd, TEXT("-ShotDir="), ShotDir);
	if (FParse::Value(Cmd, TEXT("-CamYaw="), TYaw)) { Yaw = TYaw; }
	SetHeliMode(!FParse::Param(Cmd, TEXT("Orbit")));
	UE_LOGF(LogTemp, Display, "SMASH playable %.1fs after launch", FPlatformTime::Seconds() - GStartTime);
}

void ASmashPawn::ResetTower()
{
	const double T0 = FPlatformTime::Seconds();
	for (FMissile& M : Missiles) { if (M.Actor) { M.Actor->Destroy(); } }
	Missiles.Reset();
	if (Tower) { Tower->Destroy(); }
	Tuning = FTuning();
	Tuning.Load();
	Tower = GetWorld()->SpawnActor<ATower>();
	Tower->Build(Tuning);
	LastReleased = 0;
	// 建て直した壁の中に閉じ込められないように、ビルの外へ出す
	if (FVector2D(HeliPos).Size() < 2600 && HeliPos.Z < Tower->Height() + 300)
	{
		const FVector2D Out = FVector2D(HeliPos).GetSafeNormal() * 2600;
		HeliPos.X = Out.X; HeliPos.Y = Out.Y; HeliVel = FVector::ZeroVector;
	}
	UE_LOGF(LogTemp, Display, "SMASH reset %.2fs", FPlatformTime::Seconds() - T0);
}

void ASmashPawn::Fire(const FVector& From, const FVector& Dir)
{
	FMissile M;
	M.Pos = From;
	M.Vel = Dir * Tuning.MissileSpeed;
	M.Actor = SpawnShape(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"), From, FVector(0.9f, 0.9f, 5), FLinearColor(0.9f, 0.12f, 0.05f), false);
	M.Actor->SetActorRotation(FRotationMatrix::MakeFromZ(Dir).Rotator());
	Keep.Add(M.Actor);
	Missiles.Add(M);
}

void ASmashPawn::UpdateMissiles(float Dt)
{
	for (int32 i = Missiles.Num() - 1; i >= 0; --i)
	{
		FMissile& M = Missiles[i];
		const FVector Next = M.Pos + M.Vel * Dt;
		const FVector Dir = M.Vel.GetSafeNormal();
		float T = 2;
		bool bHit = Tower && Tower->Trace(M.Pos, Next, T);
		if (!bHit && Next.Z < 0) { bHit = true; T = M.Pos.Z / FMath::Max(1.0, M.Pos.Z - Next.Z); }
		M.Life += Dt;
		if (bHit)
		{
			const FVector P = FMath::Lerp(M.Pos, Next, (double)T);
			// 表面ではなく少し中へ食い込んだ所で爆発させる
			if (Tower) { Tower->Blast(P + Dir * 150, Dir); }
			Explode(P);
		}
		if (bHit || M.Life > 6)
		{
			Keep.Remove(M.Actor);
			M.Actor->Destroy();
			Missiles.RemoveAt(i);
			continue;
		}
		M.Pos = Next;
		M.Actor->SetActorLocation(Next);
	}
	for (int32 i = Flashes.Num() - 1; i >= 0; --i)
	{
		FFlash& F = Flashes[i];
		F.Age += Dt;
		if (!F.Actor.IsValid()) { Flashes.RemoveAt(i); continue; }
		if (F.Age > 0.22f) { F.Actor->Destroy(); Flashes.RemoveAt(i); continue; }
		F.Actor->SetActorScale3D(FVector(FMath::Sin(F.Age / 0.22f * PI) * Tuning.BlastRadius / 50));
	}
}

void ASmashPawn::AutoTest(float Dt)
{
	const float Prev = AutoTime;
	AutoTime += Dt;
	for (const FAutoShot& S : AutoFire)
	{
		if (S.Time > Prev && S.Time <= AutoTime)
		{
			const FVector Out = FRotator(0, S.Yaw, 0).Vector();
			Fire(Out * 6000 + FVector(0, 0, S.Z), -Out);
		}
	}
	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		// 本物のキーやマウスと同じ入口へ送る（マウスの動きだけは、その秒から0.5秒かけて直接足す）
		for (const FAutoKey& K : AutoKeys)
		{
			if (K.Key.IsAxis1D())
			{
				if (AutoTime > K.Time && AutoTime <= K.Time + 0.5f) { (K.Key == EKeys::MouseX ? AutoMouse.X : AutoMouse.Y) += K.Value * Dt * 2 * 0.043; }
			}
			else if (K.Time > Prev && K.Time <= AutoTime) { PC->InputKey(FInputKeyEventArgs::CreateSimulated(K.Key, K.Value > 0 ? IE_Pressed : IE_Released, K.Value)); }
		}
	}
	FAudioDevice* Audio = GetWorld()->GetAudioDeviceRaw();
	const bool bRecord = Audio && FParse::Param(FCommandLine::Get(), TEXT("Record"));
	if (bRecord && Prev == 0) { Audio->StartRecording(nullptr, 60); }
	for (int32 i = 0; i < AutoShots.Num(); ++i)
	{
		if (AutoShots[i] > Prev && AutoShots[i] <= AutoTime)
		{
			FScreenshotRequest::RequestScreenshot(ShotDir / FString::Printf(TEXT("t%05.1f.png"), AutoShots[i]), true, false);
			UE_LOGF(LogTemp, Display, "SMASH heli pos=(%.0f,%.0f,%.0f) aim=(%.1f,%.1f) slow=%.2f", HeliPos.X, HeliPos.Y, HeliPos.Z, Aim.Pitch, Aim.Yaw, Slow);
			UE_LOGF(LogTemp, Display, "SMASH t=%.1f %ls frame avg=%.1fms max=%.1fms", AutoTime, *Tower->Status(), FrameSum / FMath::Max(1, FrameCount) * 1000, FrameMax * 1000);
			FrameMax = FrameSum = 0; FrameCount = 0;
		}
	}
	if (AutoShots.Num() && AutoTime > AutoShots.Last() + 1)
	{
		if (bRecord)
		{
			// 実際に出た音を、そのまま32ビット小数の並びで保存する
			float Ch = 0, Hz = 0;
			const Audio::FAlignedFloatBuffer& B = Audio->StopRecording(nullptr, Ch, Hz);
			FFileHelper::SaveArrayToFile(TArrayView64<const uint8>((const uint8*)B.GetData(), B.Num() * sizeof(float)), *(ShotDir / TEXT("audio.f32")));
			UE_LOGF(LogTemp, Display, "SMASH audio samples=%d channels=%.0f rate=%.0f", B.Num(), Ch, Hz);
			AutoShots.Reset();
		}
		UKismetSystemLibrary::QuitGame(this, nullptr, EQuitPreference::Quit, true);
	}
}

/** 灰色の箱と同じく、ありものの形を組んだ仮のヘリ。前が+X。 */
void ASmashPawn::MakeHeli()
{
	Heli = GetWorld()->SpawnActor<AActor>();
	USceneComponent* Root = NewObject<USceneComponent>(Heli);
	Heli->SetRootComponent(Root);
	Root->RegisterComponent();
	auto Pivot = [&](const FVector& P)
	{
		USceneComponent* C = NewObject<USceneComponent>(Heli);
		C->SetupAttachment(Root); C->SetRelativeLocation(P); C->RegisterComponent();
		return C;
	};
	auto Part = [&](USceneComponent* To, const TCHAR* Shape, const FVector& P, const FVector& Scale, const FLinearColor& Color, const FRotator& R = FRotator::ZeroRotator)
	{
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(Heli);
		C->SetupAttachment(To);
		C->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Engine/BasicShapes/%s.%s"), Shape, Shape)));
		UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")), Heli);
		M->SetVectorParameterValue(TEXT("Color"), Color);
		C->SetMaterial(0, M);
		C->SetCollisionProfileName(TEXT("NoCollision"));
		C->SetRelativeLocationAndRotation(P, R); C->SetRelativeScale3D(Scale);
		C->RegisterComponent();
	};
	const FLinearColor Body(0.95f, 0.45f, 0.04f), Dark(0.05f, 0.06f, 0.08f), Glass(0.08f, 0.2f, 0.3f);
	Part(Root, TEXT("Sphere"), FVector(0, 0, 0), FVector(5.6f, 2.8f, 2.8f), Body);
	Part(Root, TEXT("Sphere"), FVector(150, 0, 20), FVector(2.9f, 2.4f, 2.2f), Glass);
	Part(Root, TEXT("Cube"), FVector(-470, 0, 50), FVector(6, 0.6f, 0.7f), Body);
	Part(Root, TEXT("Cube"), FVector(-770, 0, 120), FVector(1, 0.2f, 2.2f), Body);
	Part(Root, TEXT("Cylinder"), FVector(0, 0, 170), FVector(0.35f, 0.35f, 1), Dark);
	for (int32 Side : { -1, 1 })
	{
		Part(Root, TEXT("Cube"), FVector(20, Side * 125, -200), FVector(4.6f, 0.2f, 0.2f), Dark);
		Part(Root, TEXT("Cube"), FVector(20, Side * 105, -150), FVector(0.2f, 0.2f, 1), Dark);
		Part(Root, TEXT("Cylinder"), FVector(60, Side * 190, -40), FVector(0.7f, 0.7f, 2.4f), Dark, FRotator(90, 0, 0));
	}
	Rotor = Pivot(FVector(0, 0, 220));
	Part(Rotor, TEXT("Cube"), FVector::ZeroVector, FVector(12, 0.5f, 0.08f), Dark);
	Part(Rotor, TEXT("Cube"), FVector::ZeroVector, FVector(0.5f, 12, 0.08f), Dark);
	TailRotor = Pivot(FVector(-770, 30, 150));
	Part(TailRotor, TEXT("Cube"), FVector::ZeroVector, FVector(2.4f, 0.08f, 0.25f), Dark);

	const FVector Out = FRotator(0, Yaw, 0).Vector();
	HeliPos = Out * 13000 + FVector(0, 0, 4300);
	Aim = HeliRot = FRotator(0, Yaw + 180, 0);
}

void ASmashPawn::SetHeliMode(bool bOn)
{
	bHeli = bOn;
	MouseWait = 0.4f;
	bPressed = false;
	if (!bHeli)
	{
		// ヘリのいる方角から眺め始める
		if (!bAuto || HeliVel.Size() > 1) { TYaw = Yaw = FVector2D(HeliPos).IsNearlyZero() ? Yaw : HeliPos.Rotation().Yaw; }
		HeliVel = FVector::ZeroVector;
	}
	if (Hint) { Hint->SetText(FText::FromString(bHeli
		? TEXT("マウス：狙う　　クリック：ミサイル　　W A S D：移動　　E / Q：上昇 / 下降　　スペース（押している間）：スロー　　V：眺める　　R：元に戻す　　Esc：終了")
		: TEXT("クリック：ミサイル　　ドラッグ：回る　　スクロール：寄る・引く　　スペース（押している間）：スロー　　V：ヘリに戻る　　R：元に戻す　　Esc：終了"))); }
	if (Reticle) { Reticle->SetVisibility(bHeli ? EVisibility::HitTestInvisible : EVisibility::Collapsed); }
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!PC) { return; }
	if (bHeli && !bAuto)
	{
		PC->bShowMouseCursor = false;
		FInputModeGameOnly Mode;
		Mode.SetConsumeCaptureMouseDown(false);
		PC->SetInputMode(Mode);
	}
	else
	{
		PC->bShowMouseCursor = true;
		FInputModeGameAndUI Mode;
		Mode.SetHideCursorDuringCapture(false);
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		PC->SetInputMode(Mode);
	}
}

void ASmashPawn::Explode(const FVector& P)
{
	Flashes.Add({ SpawnShape(TEXT("/Engine/BasicShapes/Sphere.Sphere"), P, FVector(1), FLinearColor(1, 0.55f, 0.1f), false) });
	const float Near = FMath::Clamp(9000.f / (float)FMath::Max(1.0, FVector::Dist(P, GetActorLocation())), 0.25f, 1.f);
	Shake = FMath::Min(1.5f, Shake + Near);
	Sound->Boom(Tuning.Volume * Near);
}

void ASmashPawn::PlaceCamera(const FVector& P, FRotator R, float Real)
{
	Shake *= FMath::Exp(-4.5f * Real);
	ShakeTime += Real * 22;
	const float A = Shake * Tuning.Shake * 1.1f;
	R.Pitch += FMath::PerlinNoise1D(ShakeTime) * A;
	R.Yaw += FMath::PerlinNoise1D(ShakeTime + 100.3f) * A;
	R.Roll += FMath::PerlinNoise1D(ShakeTime + 200.7f) * A;
	SetActorLocationAndRotation(P, R);
}

void ASmashPawn::TickHeli(APlayerController* PC, float Real)
{
	// スロー中もヘリはあまり遅くならない。崩れていく周りを飛び回って眺められる
	const float HeliDt = Real * FMath::Lerp(1.f, Slow, 0.5f);
	auto Down = [&](const FKey& A, const FKey& B) { return PC && (PC->IsInputKeyDown(A) || PC->IsInputKeyDown(B)) ? 1.f : 0.f; };
	if (PC)
	{
		float X = 0, Y = 0;
		PC->GetInputMouseDelta(X, Y);
		// 切り替え直後は、カーソルが中央へ移された分が一度に入ってくるので捨てる
		MouseWait -= Real;
		if (MouseWait > 0) { X = Y = 0; }
		else if (MouseWait > -Real) { UE_LOGF(LogTemp, Display, "SMASH mouse ready captured=%d aim=(%.1f,%.1f)", GEngine->GameViewport->Viewport->HasMouseCapture(), Aim.Pitch, Aim.Yaw); }
		// 自動確認では、そばで動かした本物のマウスが混ざらないように、台本の動きだけを使う
		if (bAuto) { X = AutoMouse.X; Y = AutoMouse.Y; AutoMouse = FVector2D::ZeroVector; }
		Aim.Yaw = FRotator::NormalizeAxis(Aim.Yaw + X * Tuning.AimSpeed);
		Aim.Pitch = FMath::Clamp(Aim.Pitch + Y * Tuning.AimSpeed, -75.0, 50.0);
	}
	const FRotator Flat(0, Aim.Yaw, 0);
	const FVector Fwd = Flat.Vector(), Side = FRotationMatrix(Flat).GetScaledAxis(EAxis::Y);
	const float F = Down(EKeys::W, EKeys::Up) - Down(EKeys::S, EKeys::Down), R = Down(EKeys::D, EKeys::Right) - Down(EKeys::A, EKeys::Left);
	const float U = Down(EKeys::E, EKeys::PageUp) - Down(EKeys::Q, EKeys::PageDown);
	const FVector Want = (Fwd * F + Side * R).GetClampedToMaxSize(1) * Tuning.HeliSpeed + FVector(0, 0, U * Tuning.HeliClimb);
	HeliVel += (Want - HeliVel) * (1 - FMath::Exp(-2.6f * HeliDt));

	// 立っている建物にはぶつかって跳ね返る。崩れた破片は気にせず飛べる
	const FVector Step = HeliVel * HeliDt;
	float T;
	if (Tower && Step.Size() > 0.1 && Tower->Trace(HeliPos, HeliPos + Step + Step.GetSafeNormal() * 700, T, true)) { HeliVel *= -0.35f; }
	else { HeliPos += Step; }
	HeliPos.Z = FMath::Clamp(HeliPos.Z, 350.0, 20000.0);
	const FVector2D Far = FVector2D(HeliPos).GetClampedToMaxSize(60000);
	HeliPos.X = Far.X; HeliPos.Y = Far.Y;

	// 進む向きに機体を傾ける
	const FRotator Tilt(Aim.Pitch * 0.35f - (HeliVel | Fwd) / Tuning.HeliSpeed * 16, Aim.Yaw, (HeliVel | Side) / Tuning.HeliSpeed * 22);
	HeliRot = FMath::RInterpTo(HeliRot, Tilt, HeliDt, 7);
	Heli->SetActorLocationAndRotation(HeliPos, HeliRot);
	Rotor->AddLocalRotation(FRotator(0, FMath::Fmod(1500 * Real * Slow, 360), 0));
	TailRotor->AddLocalRotation(FRotator(FMath::Fmod(1900 * Real * Slow, 360), 0, 0));

	const FVector Look = Aim.Vector(), Up = FRotationMatrix(Aim).GetScaledAxis(EAxis::Z);
	const FVector Pivot = HeliPos + Up * 900;
	FVector Cam = Pivot - Look * 3600;
	if (Tower && Tower->Trace(Pivot, Cam, T, true)) { Cam = FMath::Lerp(Pivot, Cam, FMath::Max(0.05, T - 0.08)); }
	Cam.Z = FMath::Max(Cam.Z, 80.0);

	if (PC && PC->WasInputKeyJustPressed(EKeys::LeftMouseButton))
	{
		// 画面中央の印が指している物を狙う
		FVector Target = Cam + Look * 60000;
		if (Tower && Tower->Trace(Cam, Target, T)) { Target = FMath::Lerp(Cam, Target, (double)T); }
		else if (Look.Z < -0.001) { Target = Cam + Look * FMath::Min(60000.0, Cam.Z / -Look.Z); }
		Pod = -Pod;
		const FVector Muzzle = HeliPos + HeliRot.RotateVector(FVector(250, Pod * 190, -40));
		const FVector To = (Target - Muzzle).GetSafeNormal();
		Fire(Muzzle, (To | Look) > 0.3 ? To : Look);
	}
	PlaceCamera(Cam, Aim, Real);
}

void ASmashPawn::TickOrbit(APlayerController* PC, float Real)
{
	if (PC)
	{
		FVector2D Mouse = LastMouse;
		PC->GetMousePosition(Mouse.X, Mouse.Y);
		const bool bLeft = PC->IsInputKeyDown(EKeys::LeftMouseButton), bRight = PC->IsInputKeyDown(EKeys::RightMouseButton);
		const bool bDown = bLeft || bRight;
		if (PC->WasInputKeyJustPressed(EKeys::LeftMouseButton) || PC->WasInputKeyJustPressed(EKeys::RightMouseButton))
		{
			bPressed = true; Dragged = 0; LastMouse = PressMouse = Mouse;
		}
		if (bPressed && bDown)
		{
			const FVector2D D = Mouse - LastMouse;
			Dragged += D.Size();
			if (Dragged > 8)
			{
				TYaw += D.X * 0.25f;
				TPitch = FMath::Clamp(TPitch - D.Y * 0.2f, -80.f, 12.f);
			}
		}
		if (bPressed && PC->WasInputKeyJustReleased(EKeys::LeftMouseButton) && Dragged <= 8)
		{
			FVector From, Dir;
			if (PC->DeprojectScreenPositionToWorld(PressMouse.X, PressMouse.Y, From, Dir))
			{
				// 狙いは画面の線上のまま、少し手前から撃ち出す
				Fire(From + Dir * FMath::Max(200.f, Dist - 9000.f), Dir);
			}
		}
		if (!bDown) { bPressed = false; }
		LastMouse = Mouse;
		if (PC->WasInputKeyJustPressed(EKeys::MouseScrollUp)) { TDist *= 0.92f; }
		if (PC->WasInputKeyJustPressed(EKeys::MouseScrollDown)) { TDist *= 1.08f; }
		TDist = FMath::Clamp(TDist, 3000.f, 40000.f);
	}

	const float K = 1 - FMath::Exp(-14 * Real);
	Yaw += (TYaw - Yaw) * K; Pitch += (TPitch - Pitch) * K; Dist += (TDist - Dist) * K;
	const FRotator R(Pitch, Yaw + 180, 0);
	FVector P = Focus - R.Vector() * Dist;
	P.Z = FMath::Max(P.Z, 150.0);
	PlaceCamera(P, (Focus - P).Rotation(), Real);
}

void ASmashPawn::Tick(float Dt)
{
	Super::Tick(Dt);
	const float Real = FApp::GetDeltaTime();
	FrameMax = FMath::Max(FrameMax, Real); FrameSum += Real; ++FrameCount;
	if (bAuto && Real > 0.05f) { UE_LOGF(LogTemp, Display, "SMASH slow frame %.0fms at t=%.2f", Real * 1000, AutoTime); }
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (PC)
	{
		if (PC->WasInputKeyJustPressed(EKeys::V)) { SetHeliMode(!bHeli); }
		if (PC->WasInputKeyJustPressed(EKeys::R)) { ResetTower(); }
		if (PC->WasInputKeyJustPressed(EKeys::Escape)) { UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, true); }
	}
	const float WantSlow = PC && PC->IsInputKeyDown(EKeys::SpaceBar) ? Tuning.SlowRate : 1;
	Slow = FMath::IsNearlyEqual(Slow, WantSlow, 0.005f) ? WantSlow : FMath::Lerp(Slow, WantSlow, 1 - FMath::Exp(-12 * Real));
	UGameplayStatics::SetGlobalTimeDilation(this, Slow);

	if (bAuto) { AutoTest(Real); }
	UpdateMissiles(Dt);

	// 部材が外れた数に合わせて、崩れる音を重ねる
	CrunchTimer += Dt;
	if (CrunchTimer > 0.14f)
	{
		CrunchTimer = 0;
		const int32 Now = Tower->NumReleased(), New = Now - LastReleased;
		LastReleased = Now;
		const float Near = FMath::Clamp(9000.f / (float)FMath::Max(1.0, FVector::Dist(Focus, GetActorLocation())), 0.25f, 1.f);
		if (New >= 4) { Sound->Crunch(Tuning.Volume * Near * FMath::Clamp(FMath::Sqrt(New / 60.f), 0.15f, 0.9f)); }
	}
	Sound->Update(Real, FMath::GetMappedRangeValueClamped(FVector2f(0.2f, 1), FVector2f(0.5f, 1), Slow));

	if (bHeli) { TickHeli(PC, Real); } else { TickOrbit(PC, Real); }
}
