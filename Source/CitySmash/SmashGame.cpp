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
#include "DynamicRHI.h"
#include "RenderTimer.h"
#include "RHIStats.h"
#include "Styling/CoreStyle.h"
#include "UnrealClient.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

static constexpr float Spacing = 3500; // ビルの間隔（隣の壁まで約14m）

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
	Keep.Add(SpawnShape(TEXT("/Engine/BasicShapes/Cube.Cube"), FVector(0, 0, -8), FVector(200, 95, 0.2f), FLinearColor(0.42f, 0.42f, 0.42f), false));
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
		GEngine->GameViewport->AddViewportWidgetContent(
			SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(60).Visibility(EVisibility::HitTestInvisible)
			[
				SAssignNew(Banner, STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 44))
				.ColorAndOpacity(FLinearColor(1, 0.55f, 0.1f))
				.ShadowOffset(FVector2D(2, 2))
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
	SetMode(FParse::Param(Cmd, TEXT("Orbit")) ? EMode::Orbit : FParse::Param(Cmd, TEXT("KeyMode")) ? EMode::Keys : EMode::Mouse);
	UE_LOGF(LogTemp, Display, "SMASH playable %.1fs after launch", FPlatformTime::Seconds() - GStartTime);
}

void ASmashPawn::MakeTypes()
{
	const FString Key = FString::Printf(TEXT("%d %f %f %f"), Tuning.Floors, Tuning.ElementStrength, Tuning.ShardStrength, Tuning.CrackSpread);
	if (Key == TypesKey) { return; }
	TypesKey = Key;
	const double T0 = FPlatformTime::Seconds();
	Types.Reset();
	auto Add = [&](int32 Floors, int32 X, int32 Y, const FLinearColor& Wall)
	{
		UTowerType* T = NewObject<UTowerType>(this);
		T->Make(Tuning, Floors, X, Y, Wall);
		Types.Add(T);
	};
	Add(Tuning.Floors, 4, 4, FLinearColor(0.50f, 0.53f, 0.56f)); // 標準
	Add(30, 3, 3, FLinearColor(0.44f, 0.52f, 0.60f));            // 細くて高い
	Add(12, 5, 4, FLinearColor(0.60f, 0.50f, 0.42f));            // 低くて広い
	Add(16, 3, 4, FLinearColor(0.58f, 0.57f, 0.50f));            // 中くらい
	UE_LOGF(LogTemp, Display, "SMASH types %.2fs", FPlatformTime::Seconds() - T0);
}

void ASmashPawn::ResetTower()
{
	const double T0 = FPlatformTime::Seconds();
	for (FMissile& M : Missiles) { if (M.Actor) { M.Actor->Destroy(); } }
	Missiles.Reset();
	for (ATower* T : Towers) { T->Destroy(); }
	Towers.Reset();
	if (bAuto) { int32 Seed = 1; FParse::Value(FCommandLine::Get(), TEXT("-Seed="), Seed); FMath::RandInit(Seed); }
	Tuning = FTuning();
	Tuning.Load();
	MakeTypes();
	// 2列×5棟の1ブロック。手前（y+）が最初にヘリのいる側
	static const int32 Plan[10] = { 2, 0, 1, 3, 0,   1, 3, 0, 2, 1 };
	int32 Num = 10;
	FParse::Value(FCommandLine::Get(), TEXT("-Towers="), Num);
	for (int32 i = 0; i < 10; ++i)
	{
		const int32 Order[10] = { 2, 1, 3, 0, 4, 7, 6, 8, 5, 9 };
		if (i >= Num) { break; }
		const int32 k = Order[i];
		ATower* T = GetWorld()->SpawnActor<ATower>(FVector((k % 5 - 2) * Spacing, k < 5 ? Spacing / 2 : -Spacing / 2, 0), FRotator::ZeroRotator);
		T->Build(Types[Plan[k]], Tuning);
		Towers.Add(T);
	}
	Tower = Towers[0];
	LastReleased = 0;
	SeenSnaps = 0; AutoSlowLeft = AutoSlowWait = 0;
	bTrack = true;
	Chain = 0; BannerLeft = 0;
	// 建て直した壁の中に閉じ込められないように、ビルの外へ出す
	for (ATower* T : Towers)
	{
		if (FVector::DistSquared2D(HeliPos, T->GetActorLocation()) < FMath::Square(2000) && HeliPos.Z < T->Height() + 300)
		{
			HeliPos.Z = T->Height() + 1200; HeliVel = FVector::ZeroVector;
		}
	}
	UE_LOGF(LogTemp, Display, "SMASH reset towers=%d %.2fs", Towers.Num(), FPlatformTime::Seconds() - T0);
}

bool ASmashPawn::Trace(const FVector& A, const FVector& B, float& OutT, bool bStandingOnly, ATower** Which) const
{
	OutT = 2;
	for (ATower* X : Towers)
	{
		float T;
		if (X->Trace(A, B, T, bStandingOnly) && T < OutT) { OutT = T; if (Which) { *Which = X; } }
	}
	return OutT <= 1;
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
		ATower* Struck = nullptr;
		bool bHit = Trace(M.Pos, Next, T, false, &Struck);
		if (!bHit && Next.Z < 0) { bHit = true; T = M.Pos.Z / FMath::Max(1.0, M.Pos.Z - Next.Z); }
		M.Life += Dt;
		if (bHit)
		{
			if (Struck) { Struck->bShot = true; }
			const FVector P = FMath::Lerp(M.Pos, Next, (double)T);
			// 入口に穴を開け、奥まで食い込んだ所で大きく爆発させる。奥の柱が先になくなるので、撃った向きへ倒れやすい
			FVector Deep = P + Dir * (Struck && Struck->StandingRatio() > 0.5f ? FMath::Max(150.0, Struck->Depth(Dir) * Tuning.Pierce) : 150.0);
			Deep.Z = FMath::Max(Deep.Z, 150.0); // 地面の下では爆発させない
			for (ATower* X : Towers) { X->Thaw(FBox::BuildAABB(Deep, FVector(Tuning.BlastRadius * 2))); }
			for (ATower* X : Towers)
			{
				if (!Deep.Equals(P, 160)) { X->Blast(P + Dir * 50, Dir, 1, 0.5f); }
				X->Blast(Deep, Dir);
			}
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

/** 倒れてきた塊が隣のビルを押し、耐えきれなくなったら次が倒れる */
void ASmashPawn::UpdateChain(float Dt, float Real)
{
	BannerLeft -= Real;
	if (Banner) { Banner->SetVisibility(BannerLeft > 0 ? EVisibility::HitTestInvisible : EVisibility::Collapsed); }
	for (ATower* X : Towers)
	{
		if (X->Topples == X->SeenTopples) { continue; }
		if (X->SeenTopples == 0 && !X->bShot)
		{
			// ミサイルを当てていないのに倒れた＝巻き込まれた
			++Chain;
			BannerLeft = 4;
			if (Banner) { Banner->SetText(FText::FromString(FString::Printf(TEXT("%d 棟 巻き込み！"), Chain))); }
			if (bTrack) { Tower = X; } // カメラは次に倒れるビルを追う
			UE_LOGF(LogTemp, Display, "SMASH chain %d", Chain);
		}
		X->SeenTopples = X->Topples;
		// 倒れるビルに載っている、またはもたれている破片が宙に残らないようにする
		const FBox Area = FBox::BuildAABB(X->GetActorLocation() + FVector(0, 0, X->Height() / 2), FVector(1700, 1700, X->Height() / 2 + 1000));
		for (ATower* Y : Towers) { Y->Thaw(Area); }
	}
	ChainTimer += Dt;
	if (ChainTimer < 0.08f || Tuning.ChainResist <= 0) { return; }
	for (ATower* X : Towers)
	{
		if (!X->HasFallen()) { continue; }
		for (ATower* Y : Towers)
		{
			if (X != Y && X->PressOn(*Y, ChainTimer)) { Shake = FMath::Min(1.5f, Shake + 0.5f); Sound->Boom(Tuning.Volume * 0.6f); }
		}
		X->RememberPositions();
	}
	ChainTimer = 0;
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
			if (K.Key == FKey(TEXT("CurX")) || K.Key == FKey(TEXT("CurY")))
			{
				// カーソルの位置（画面の幅・高さを1とする）
				if (K.Time > Prev && K.Time <= AutoTime) { (K.Key == FKey(TEXT("CurX")) ? AutoCursor.X : AutoCursor.Y) = K.Value; }
			}
			else if (K.Key.IsAxis1D())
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
			UE_LOGF(LogTemp, Display, "SMASH heli pos=(%.0f,%.0f,%.0f) aim=(%.1f,%.1f) slow=%.2f moving=%d", HeliPos.X, HeliPos.Y, HeliPos.Z, Aim.Pitch, Aim.Yaw, Slow, bMoving);
			int32 St = 0, Fr = 0, Ac = 0, To = 0, Touched = 0, Fz = 0;
			for (ATower* X : Towers) { X->AddStatus(St, Fr, Ac, To); Touched += X->IsTouched(); Fz += X->NumFrozen(); }
			UE_LOGF(LogTemp, Display, "SMASH t=%.1f touched=%d chain=%d standing=%d/%d released=%d active=%d frozen=%d frame avg=%.1fms max=%.1fms game=%.1f render=%.1f gpu=%.1f", AutoTime, Touched, Chain, St, To, Fr, Ac, Fz, FrameSum / FMath::Max(1, FrameCount) * 1000, FrameMax * 1000, CostGame / FMath::Max(1, FrameCount), CostRender / FMath::Max(1, FrameCount), CostGpu / FMath::Max(1, FrameCount));
			for (ATower* X : Towers) { if (X->HasFallen()) { UE_LOGF(LogTemp, Display, "SMASH fallen %ls", *X->Top()); } }
			FrameMax = FrameSum = 0; FrameCount = 0; CostGame = CostRender = CostGpu = 0;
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
	HeliPos = Out * 16000 + FVector(0, 0, 6500);
	Aim = HeliRot = FRotator(0, Yaw + 180, 0);
	Marker = SpawnShape(TEXT("/Engine/BasicShapes/Sphere.Sphere"), FVector::ZeroVector, FVector(1), FLinearColor(0.1f, 0.8f, 1), false);
	Marker->SetActorHiddenInGame(true);
}

void ASmashPawn::SetMode(EMode NewMode)
{
	Mode = NewMode;
	MouseWait = 0.4f;
	bPressed = bMoving = false;
	Marker->SetActorHiddenInGame(true);
	HeliVel = FVector::ZeroVector;
	if (Mode == EMode::Orbit) { TYaw = Yaw = HeliPos.Rotation().Yaw; } // ヘリのいる方角から眺め始める
	if (Hint) { Hint->SetText(FText::FromString(
		Mode == EMode::Mouse ? TEXT("左クリック：ミサイル　　右クリック：そちらへ飛ぶ　　左ドラッグ：見回す　　スクロール：寄る・引く　　R：元に戻す　　V：操作を切り替える　　Esc：終了") :
		Mode == EMode::Orbit ? TEXT("【眺める】クリック：ミサイル　　ドラッグ：回る　　スクロール：寄る・引く　　スペース：スロー　　R：元に戻す　　V：操作を切り替える　　Esc：終了") :
		TEXT("【キーボード】マウス：狙う　　クリック：ミサイル　　W A S D：移動　　E / Q：上昇 / 下降　　スペース：スロー　　R：元に戻す　　V：操作を切り替える　　Esc：終了"))); }
	if (Reticle) { Reticle->SetVisibility(Mode == EMode::Keys ? EVisibility::HitTestInvisible : EVisibility::Collapsed); }
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!PC) { return; }
	PC->CurrentMouseCursor = Mode == EMode::Mouse ? EMouseCursor::Crosshairs : EMouseCursor::Default;
	if (Mode == EMode::Keys && !bAuto)
	{
		PC->bShowMouseCursor = false;
		FInputModeGameOnly Input;
		Input.SetConsumeCaptureMouseDown(false);
		PC->SetInputMode(Input);
	}
	else
	{
		PC->bShowMouseCursor = true;
		FInputModeGameAndUI Input;
		Input.SetHideCursorDuringCapture(false);
		Input.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		PC->SetInputMode(Input);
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

bool ASmashPawn::Cursor(APlayerController* PC, FVector2D& Out) const
{
	if (!bAuto) { return PC->GetMousePosition(Out.X, Out.Y); }
	int32 W = 0, H = 0; PC->GetViewportSize(W, H);
	Out = AutoCursor * FVector2D(W, H);
	return true;
}

bool ASmashPawn::Pick(const FVector& From, const FVector& Dir, FVector& Out, ATower** Which) const
{
	float T;
	Out = From + Dir * 60000;
	if (Trace(From, Out, T, false, Which)) { Out = FMath::Lerp(From, Out, (double)T); return true; }
	if (Dir.Z < -0.001) { Out = From + Dir * FMath::Min(60000.0, From.Z / -Dir.Z); }
	return false;
}

void ASmashPawn::FireAt(const FVector& Target, const FVector& Look)
{
	Pod = -Pod;
	const FVector Muzzle = HeliPos + HeliRot.RotateVector(FVector(250, Pod * 190, -40));
	const FVector To = (Target - Muzzle).GetSafeNormal();
	Fire(Muzzle, (To | Look) > 0.3 ? To : Look);
}

FVector ASmashPawn::SteerByKeys(APlayerController* PC, float Real)
{
	auto Down = [&](const FKey& A, const FKey& B) { return PC->IsInputKeyDown(A) || PC->IsInputKeyDown(B) ? 1.f : 0.f; };
	float X = 0, Y = 0;
	PC->GetInputMouseDelta(X, Y);
	// 切り替え直後は、カーソルが中央へ移された分が一度に入ってくるので捨てる
	MouseWait -= Real;
	if (MouseWait > 0) { X = Y = 0; }
	// 自動確認では、そばで動かした本物のマウスが混ざらないように、台本の動きだけを使う
	if (bAuto) { X = AutoMouse.X; Y = AutoMouse.Y; AutoMouse = FVector2D::ZeroVector; }
	Aim.Yaw = FRotator::NormalizeAxis(Aim.Yaw + X * Tuning.AimSpeed);
	Aim.Pitch = FMath::Clamp(Aim.Pitch + Y * Tuning.AimSpeed, -75.0, 50.0);
	if (PC->WasInputKeyJustPressed(EKeys::LeftMouseButton))
	{
		// 画面中央の印が指している物を狙う
		FVector Target;
		Pick(GetActorLocation(), Aim.Vector(), Target);
		FireAt(Target, Aim.Vector());
	}
	const FRotator Flat(0, Aim.Yaw, 0);
	const float F = Down(EKeys::W, EKeys::Up) - Down(EKeys::S, EKeys::Down), R = Down(EKeys::D, EKeys::Right) - Down(EKeys::A, EKeys::Left);
	const float U = Down(EKeys::E, EKeys::PageUp) - Down(EKeys::Q, EKeys::PageDown);
	return (Flat.Vector() * F + FRotationMatrix(Flat).GetScaledAxis(EAxis::Y) * R).GetClampedToMaxSize(1) * Tuning.HeliSpeed + FVector(0, 0, U * Tuning.HeliClimb);
}

FVector ASmashPawn::SteerByMouse(APlayerController* PC, float Real)
{
	FVector2D Mouse = LastMouse;
	Cursor(PC, Mouse);
	FVector From = GetActorLocation(), Dir = Aim.Vector(), Target;

	// 左：動かさずに離せばその場所へミサイル、動かせば見回す
	if (PC->WasInputKeyJustPressed(EKeys::LeftMouseButton)) { bPressed = true; Dragged = 0; LastMouse = PressMouse = Mouse; }
	if (bPressed && PC->IsInputKeyDown(EKeys::LeftMouseButton))
	{
		const FVector2D D = Mouse - LastMouse;
		Dragged += D.Size();
		if (Dragged > 8)
		{
			bTrack = false;
			Aim.Yaw = FRotator::NormalizeAxis(Aim.Yaw + D.X * 0.2f);
			Aim.Pitch = FMath::Clamp(Aim.Pitch - D.Y * 0.16f, -75.0, 40.0);
		}
	}
	if (bPressed && PC->WasInputKeyJustReleased(EKeys::LeftMouseButton))
	{
		bPressed = false;
		if (Dragged <= 8 && PC->DeprojectScreenPositionToWorld(PressMouse.X, PressMouse.Y, From, Dir))
		{
			ATower* Which = nullptr;
			if (Pick(From, Dir, Target, &Which)) { bTrack = true; Tower = Which; }
			FireAt(Target, Dir);
		}
	}
	LastMouse = Mouse;
	if (PC->WasInputKeyJustPressed(EKeys::MouseScrollUp)) { THeliDist *= 0.9f; }
	if (PC->WasInputKeyJustPressed(EKeys::MouseScrollDown)) { THeliDist *= 1.1f; }
	THeliDist = FMath::Clamp(THeliDist, 2500.f, 14000.f);

	// 右：指した所へ飛び続ける。押したままなら、カーソルを追いかける
	if (PC->IsInputKeyDown(EKeys::RightMouseButton) && PC->DeprojectScreenPositionToWorld(Mouse.X, Mouse.Y, From, Dir))
	{
		const bool bBuilding = Pick(From, Dir, Target);
		Marker->SetActorLocation(Target);
		Marker->SetActorScale3D(FVector(FMath::Clamp(FVector::Dist(From, Target) / 9000, 0.6, 5.0)));
		if (bBuilding)
		{
			// ビルを指したら、その高さで少し手前まで。すでに近ければ高さだけ変える
			const FVector2D Away = FVector2D(HeliPos - Target);
			const FVector2D P = FVector2D(Target) + Away.GetSafeNormal() * FMath::Min(3800.0, Away.Size());
			Dest = FVector(P.X, P.Y, Target.Z);
		}
		else if (Dir.Z < -0.001 && Target.Z < 10) { Dest = Target + FVector(0, 0, 1500); } // 地面なら、その上空の低い所
		else { Dest = HeliPos + Dir * 60000; }                                                // 空なら、その向きへどこまでも
		bMoving = true;
	}
	FVector Want = FVector::ZeroVector;
	if (bMoving)
	{
		Want = ((Dest - HeliPos) * 1.3).GetClampedToMaxSize(Tuning.HeliSpeed);
		if (FVector::Dist(Dest, HeliPos) < 150) { bMoving = false; }
		// 行く手に立っているビルがあれば、近い側から回り込む
		float T;
		const FVector Ahead = Want.GetSafeNormal2D() * 3200;
		ATower* Block = nullptr;
		if (Trace(HeliPos, HeliPos + Ahead, T, true, &Block))
		{
			const FVector Radial = (HeliPos - Block->GetActorLocation()).GetSafeNormal2D();
			const bool bDestNear = FVector::DistSquared2D(Dest, HeliPos) < FMath::Square(3200.0 * T);
			if ((Want | Radial) < 0 && !bDestNear)
			{
				FVector Tan(-Radial.Y, Radial.X, 0);
				if ((Tan | Want) < 0) { Tan = -Tan; }
				Want = Tan * Tuning.HeliSpeed + Radial * Tuning.HeliSpeed * 0.25f + FVector(0, 0, Want.Z);
			}
		}
	}
	Marker->SetActorHiddenInGame(!bMoving);

	if (bTrack && Tower)
	{
		// ビルが低くなるにつれて、見る高さも下げる
		const float Ratio = Tower->StandingRatio();
		const FVector Look = Tower->GetActorLocation() + FVector(0, 0, FMath::Lerp(500.0, Tower->Height() * 0.48, (double)Ratio));
		FRotator To = (Look - (HeliPos + FVector(0, 0, 1200))).Rotation();
		To.Pitch = FMath::Clamp(To.Pitch, -75.0, 30.0);
		Aim = FMath::RInterpTo(Aim, To, Real, 2.2f);
	}
	return Want;
}

void ASmashPawn::TickHeli(APlayerController* PC, float Real)
{
	// スロー中もヘリはあまり遅くならない。崩れていく周りを飛び回って眺められる
	const float HeliDt = Real * FMath::Lerp(1.f, Slow, 0.5f);
	const FVector Want = !PC ? FVector::ZeroVector : Mode == EMode::Keys ? SteerByKeys(PC, Real) : SteerByMouse(PC, Real);
	const FRotator Flat(0, Aim.Yaw, 0);
	const FVector Fwd = Flat.Vector(), Side = FRotationMatrix(Flat).GetScaledAxis(EAxis::Y);
	HeliVel += (Want - HeliVel) * (1 - FMath::Exp(-2.6f * HeliDt));

	// 立っている建物にはぶつかって跳ね返る。崩れた破片は気にせず飛べる
	const FVector Step = HeliVel * HeliDt;
	float T;
	if (Step.Size() > 0.1 && Trace(HeliPos, HeliPos + Step + Step.GetSafeNormal() * 700, T, true)) { HeliVel *= -0.35f; }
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
	// マウス操作では画面のどこでも撃てるように、ヘリを小さめ・下寄りに映す
	HeliDist += (THeliDist - HeliDist) * (1 - FMath::Exp(-12 * Real));
	const float Back = Mode == EMode::Keys ? 3600 : HeliDist;
	const FVector Pivot = HeliPos + Up * (Mode == EMode::Keys ? 900 : 0.27f * Back);
	FVector Cam = Pivot - Look * Back;
	if (Trace(Pivot, Cam, T, true)) { Cam = FMath::Lerp(Pivot, Cam, FMath::Max(0.05, T - 0.08)); }
	Cam.Z = FMath::Max(Cam.Z, 80.0);

	PlaceCamera(Cam, Aim, Real);
}

void ASmashPawn::TickOrbit(APlayerController* PC, float Real)
{
	if (PC)
	{
		FVector2D Mouse = LastMouse;
		Cursor(PC, Mouse);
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
	const FVector Center = Tower->GetActorLocation() + FVector(0, 0, Tower->Height() * 0.48);
	FVector P = Center - R.Vector() * Dist;
	P.Z = FMath::Max(P.Z, 150.0);
	PlaceCamera(P, (Center - P).Rotation(), Real);
}

void ASmashPawn::Tick(float Dt)
{
	Super::Tick(Dt);
	const float Real = FApp::GetDeltaTime();
	FrameMax = FMath::Max(FrameMax, Real); FrameSum += Real; ++FrameCount;
	CostGame += FPlatformTime::ToMilliseconds(GGameThreadTime); CostRender += FPlatformTime::ToMilliseconds(GRenderThreadTime); CostGpu += FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles());
	if (bAuto && Real > 0.05f) { UE_LOGF(LogTemp, Display, "SMASH slow frame %.0fms at t=%.2f", Real * 1000, AutoTime); }
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (PC)
	{
		if (PC->WasInputKeyJustPressed(EKeys::V)) { SetMode((EMode)(((int32)Mode + 1) % 3)); }
		if (PC->WasInputKeyJustPressed(EKeys::R)) { ResetTower(); }
		if (PC->WasInputKeyJustPressed(EKeys::Escape)) { UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, true); }
	}
	// 倒れるビルが空中で折れた瞬間に、自動で少しの間スローにする
	AutoSlowLeft -= Real; AutoSlowWait -= Real;
	int32 Snaps = 0, Now = 0;
	for (ATower* X : Towers) { Snaps += X->Snaps; Now += X->NumReleased(); }
	if (Snaps > SeenSnaps)
	{
		SeenSnaps = Snaps;
		if (AutoSlowWait <= 0) { AutoSlowLeft = Tuning.AutoSlow; AutoSlowWait = Tuning.AutoSlow + 6; }
	}
	const float WantSlow = AutoSlowLeft > 0 || (PC && PC->IsInputKeyDown(EKeys::SpaceBar)) ? Tuning.SlowRate : 1;
	Slow = FMath::IsNearlyEqual(Slow, WantSlow, 0.005f) ? WantSlow : FMath::Lerp(Slow, WantSlow, 1 - FMath::Exp(-12 * Real));
	UGameplayStatics::SetGlobalTimeDilation(this, Slow);

	if (bAuto) { AutoTest(Real); }
	UpdateMissiles(Dt);
	UpdateChain(Dt, Real);

	// 部材が外れた数に合わせて、崩れる音を重ねる
	CrunchTimer += Dt;
	if (CrunchTimer > 0.14f)
	{
		CrunchTimer = 0;
		const int32 New = Now - LastReleased;
		LastReleased = Now;
		const float Near = FMath::Clamp(9000.f / (float)FMath::Max(1.0, FVector::Dist(Tower->GetActorLocation(), GetActorLocation())), 0.25f, 1.f);
		if (New >= 4) { Sound->Crunch(Tuning.Volume * Near * FMath::Clamp(FMath::Sqrt(New / 60.f), 0.15f, 0.9f)); }
	}
	Sound->Update(Real, FMath::GetMappedRangeValueClamped(FVector2f(0.2f, 1), FVector2f(0.5f, 1), Slow));

	if (Mode == EMode::Orbit) { TickOrbit(PC, Real); } else { TickHeli(PC, Real); }
}
