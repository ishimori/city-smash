#include "SmashGame.h"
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
#include "Kismet/KismetSystemLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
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
	ResetTower();

	if (GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->AddViewportWidgetContent(
			SNew(SBox).HAlign(HAlign_Left).VAlign(VAlign_Bottom).Padding(24)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 15))
				.ShadowOffset(FVector2D(1, 1))
				.Text(FText::FromString(TEXT("クリック：ミサイル　　ドラッグ：回る　　スクロール：寄る・引く　　R：元に戻す　　Esc：終了")))
			]);
	}
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		PC->bShowMouseCursor = true;
		FInputModeGameAndUI Mode;
		Mode.SetHideCursorDuringCapture(false);
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		PC->SetInputMode(Mode);
	}

	const TCHAR* Cmd = FCommandLine::Get();
	FString S;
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
			Flashes.Add({ SpawnShape(TEXT("/Engine/BasicShapes/Sphere.Sphere"), P, FVector(1), FLinearColor(1, 0.55f, 0.1f), false) });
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
	float ResetAt = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("-AutoR="), ResetAt) && ResetAt > Prev && ResetAt <= AutoTime)
	{
		// Rキーを押したのと同じ入力を送る
		if (APlayerController* PC = Cast<APlayerController>(GetController()))
		{
			PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::R, IE_Pressed, 1.f));
			PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::R, IE_Released, 0.f));
		}
	}
	for (int32 i = 0; i < AutoShots.Num(); ++i)
	{
		if (AutoShots[i] > Prev && AutoShots[i] <= AutoTime)
		{
			FScreenshotRequest::RequestScreenshot(ShotDir / FString::Printf(TEXT("t%05.1f.png"), AutoShots[i]), true, false);
			UE_LOGF(LogTemp, Display, "SMASH t=%.1f %ls frame avg=%.1fms max=%.1fms", AutoTime, *Tower->Status(), FrameSum / FMath::Max(1, FrameCount) * 1000, FrameMax * 1000);
			FrameMax = FrameSum = 0; FrameCount = 0;
		}
	}
	if (AutoShots.Num() && AutoTime > AutoShots.Last() + 1) { UKismetSystemLibrary::QuitGame(this, nullptr, EQuitPreference::Quit, true); }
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
		if (PC->WasInputKeyJustPressed(EKeys::R)) { ResetTower(); }
		if (PC->WasInputKeyJustPressed(EKeys::Escape)) { UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, true); }
	}
	if (bAuto) { AutoTest(Dt); }
	UpdateMissiles(Dt);

	const float K = 1 - FMath::Exp(-14 * Real);
	Yaw += (TYaw - Yaw) * K; Pitch += (TPitch - Pitch) * K; Dist += (TDist - Dist) * K;
	const FRotator R(Pitch, Yaw + 180, 0);
	FVector P = Focus - R.Vector() * Dist;
	P.Z = FMath::Max(P.Z, 150.0);
	SetActorLocationAndRotation(P, (Focus - P).Rotation());
}
