#include "SmashGame.h"
#include "Layout.h"
#include "City.h"
#include "Shapes.h"
#include "SmashSound.h"
#include "AudioDevice.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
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
#include "Components/InstancedStaticMeshComponent.h"
#include "Styling/CoreStyle.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "UnrealClient.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

/** 自動確認の間、そばで使っている本物のマウスとキーを受け付けない（台本の入力はここを通らない） */
class FBlockRealInput : public IInputProcessor
{
public:
	virtual void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}
	virtual bool HandleMouseButtonDownEvent(FSlateApplication&, const FPointerEvent&) override { UE_LOGF(LogTemp, Display, "SMASH real click blocked"); return true; }
	virtual bool HandleMouseButtonUpEvent(FSlateApplication&, const FPointerEvent&) override { return true; }
	virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication&, const FPointerEvent&) override { UE_LOGF(LogTemp, Display, "SMASH real click blocked"); return true; }
	virtual bool HandleMouseMoveEvent(FSlateApplication&, const FPointerEvent&) override { return true; }
	virtual bool HandleMouseWheelOrGestureEvent(FSlateApplication&, const FPointerEvent&, const FPointerEvent*) override { return true; }
	virtual bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& E) override { return !E.IsCommandDown(); }
	virtual bool HandleKeyUpEvent(FSlateApplication&, const FKeyEvent& E) override { return !E.IsCommandDown(); }
};

/** 向こう岸の丘（X、Y、広さ、高さ） */
static const FVector4 Hills[] = { FVector4(-80000, -116000, 50000, 7000), FVector4(-9000, -134000, 62000, 10500), FVector4(72000, -112000, 45000, 6000) };

static constexpr double AimReach = 170000; // 狙える一番遠い所。一番遠くへ下がっても、街の向こう端に届く
static constexpr float Spacing = 3500; // ビルの間隔（隣の壁まで約14m）

/** 線分が地面か水面に当たる位置（0〜1。当たらなければ2） */
static double HitGround(const FVector& A, const FVector& B)
{
	const int32 N = FMath::Clamp(FMath::CeilToInt32(FVector::Dist2D(A, B) / 200), 1, 400);
	double Prev = 0;
	for (int32 i = 1; i <= N; ++i)
	{
		const double T = (double)i / N;
		const FVector P = FMath::Lerp(A, B, T);
		if (P.Z >= City::Surface(P.Y)) { Prev = T; continue; }
		double Lo = Prev, Hi = T;
		for (int32 k = 0; k < 10; ++k) { const double M = (Lo + Hi) / 2; const FVector Q = FMath::Lerp(A, B, M); (Q.Z < City::Surface(Q.Y) ? Hi : Lo) = M; }
		return Hi;
	}
	return 2;
}

ASmashGameMode::ASmashGameMode() { DefaultPawnClass = ASmashPawn::StaticClass(); }

/** 日・空・まわりの明るさと、夜だけの明かり */
void ASmashPawn::MakeSky()
{
	UWorld* W = GetWorld();
	Sun = W->SpawnActor<ADirectionalLight>(FVector(0, 0, 20000), FRotator(-40, -135, 0));
	Sun->SetMobility(EComponentMobility::Movable);
	if (UDirectionalLightComponent* L = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
	{
		L->SetAtmosphereSunLight(true);
		L->SetDynamicShadowDistanceMovableLight(40000);
	}
	AActor* Sky = W->SpawnActor<AActor>();
	Atmos = NewObject<USkyAtmosphereComponent>(Sky);
	Sky->SetRootComponent(Atmos);
	// 海面は高さ0より下なので、空の「地面」をずっと下げる（そのままだと日が当たらず真っ黒になる）
	Atmos->TransformMode = ESkyAtmosphereTransformMode::PlanetTopAtComponentTransform;
	Atmos->SetRelativeLocation(FVector(0, 0, -20000));
	Atmos->RegisterComponent();
	Fill = W->SpawnActor<ASkyLight>();
	Fill->GetLightComponent()->SetMobility(EComponentMobility::Movable);
	Fill->GetLightComponent()->bRealTimeCapture = true;

	// 夜だけ見える、橋の電球と対岸の家の明かり
	AActor* A = W->SpawnActor<AActor>();
	UInstancedStaticMeshComponent* C = NewObject<UInstancedStaticMeshComponent>(A);
	A->SetRootComponent(C);
	C->SetMobility(EComponentMobility::Movable);
	FShape S;
	S.Box(FVector::ZeroVector, FVector(50, 50, 50), FLinearColor(1, 0.72f, 0.36f, 2.3f));
	C->SetStaticMesh(S.Make(A));
	C->SetCollisionProfileName(TEXT("NoCollision"));
	C->SetCastShadow(false);
	C->SetCustomPrimitiveDataFloat(0, 1);
	C->RegisterComponent();
	TArray<FTransform> At;
	for (const FVector& P : BridgeLamps) { At.Add(FTransform(FQuat::Identity, P, FVector(1.5))); }
	FRandomStream Rng(3);
	for (const FVector4& H : Hills) for (int32 i = 0; i < 130; ++i)
	{
		// 街を向いた斜面の、下のほうほど多く
		const double T = Rng.FRandRange(0.15f, 2.99f), Up = FMath::Square(Rng.FRand()) * 0.75 + 0.02, Out = FMath::Sqrt(1 - Up * Up);
		At.Add(FTransform(FQuat::Identity, FVector(H.X + FMath::Cos(T) * Out * H.Z, H.Y + FMath::Sin(T) * Out * H.Z * 0.625, City::SeaZ + Up * H.W + 60), FVector(Rng.FRandRange(1.4f, 2.8f))));
	}
	C->AddInstances(At, false, true);
	Bulbs = C;

	// 夜でもヘリの形が分かるように、すぐ後ろの上から照らす小さな灯り
	HeliLamp = NewObject<UPointLightComponent>(Heli);
	HeliLamp->SetupAttachment(Heli->GetRootComponent());
	HeliLamp->bUseInverseSquaredFalloff = false;
	HeliLamp->LightFalloffExponent = 1.5f;
	HeliLamp->SetIntensity(5); HeliLamp->SetAttenuationRadius(1500); HeliLamp->SetLightColor(FLinearColor(1, 0.86f, 0.66f)); HeliLamp->SetCastShadows(false);
	HeliLamp->SetRelativeLocation(FVector(-450, 0, 550));
	HeliLamp->RegisterComponent();
}

void ASmashPawn::SetHour(int32 Hour)
{
	struct FHour { FRotator Sun; float Power; FLinearColor Color; float Fill; FLinearColor FillColor; float Lit, Smoke; FLinearColor Sky; };
	// 向きは、生成時の指定には標準の傾き（-46度）が足されて真上からの光になるので、後から決める
	static const FHour Table[FLayout::Hours] = {
		{ FRotator(-38, -155, 0), 6, FLinearColor(1, 0.91f, 0.78f), 1.6f, FLinearColor(1.0f, 0.9f, 0.78f), 0, 1, FLinearColor::White },       // 午後のあたたかい日ざし
		{ FRotator(-11, -160, 0), 6.5f, FLinearColor(1, 0.72f, 0.50f), 4.5f, FLinearColor(0.70f, 0.70f, 1.05f), 0.55f, 0.62f, FLinearColor(1.9f, 1.0f, 1.05f) }, // 沈む前の低い日
		{ FRotator(-42, -150, 0), 1.6f, FLinearColor(0.46f, 0.64f, 1), 3, FLinearColor(0.54f, 0.68f, 1), 0.85f, 0.30f, FLinearColor(0.9f, 0.85f, 0.75f) } };  // 月明かり
	const FHour& H = Table[Hour];
	Sun->SetActorRotation(H.Sun);
	Sun->GetLightComponent()->SetIntensity(H.Power);
	Sun->GetLightComponent()->SetLightColor(H.Color);
	Fill->GetLightComponent()->SetIntensity(H.Fill);
	Fill->GetLightComponent()->SetLightColor(H.FillColor);
	Fill->GetLightComponent()->MarkRenderStateDirty();
	Atmos->SetSkyLuminanceFactor(H.Sky);
	Lit = H.Lit;
	Dust.Light = H.Smoke;
	Street.SetNight(H.Lit);
	Bulbs->SetVisibility(H.Lit > 0);
	HeliLamp->SetVisibility(Hour == 2); TankLamp->SetVisibility(Hour == 2);
	for (UStaticMeshComponent* P : TankParts) { P->SetCustomPrimitiveDataFloat(0, H.Lit); }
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
	Camera->PostProcessSettings.bOverride_MotionBlurAmount = true; // 動きのぼかしは酔いやすいので切る
	Camera->PostProcessSettings.MotionBlurAmount = 0;
	FPostProcessSettings& Look = Camera->PostProcessSettings;
	Look.bOverride_BloomIntensity = true; Look.BloomIntensity = 0.5f; // 炎と火花がにじむ
	Look.bOverride_AmbientOcclusionIntensity = true; Look.AmbientOcclusionIntensity = 0.8f; // すき間や床下を暗くする
	Look.bOverride_AmbientOcclusionRadius = true; Look.AmbientOcclusionRadius = 250;
	Look.bOverride_AmbientOcclusionFadeDistance = true; Look.AmbientOcclusionFadeDistance = 30000;
	Look.bOverride_AmbientOcclusionFadeRadius = true; Look.AmbientOcclusionFadeRadius = 10000;
	Look.bOverride_ColorSaturation = true; Look.ColorSaturation = FVector4(1.12, 1.12, 1.12, 1);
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
	MakeGround();
	MakeHeli();
	MakeTank();
	Dust.Begin(GetWorld());
	Street.Begin(GetWorld());
	Replay.Begin(GetWorld(), Street, Dust, Sound);
	{
		// 自動確認では、遊んだ人の記録を書き換えない（-ScoreFile= で別のファイルを使える）
		FString File, Before, Skip;
		const TCHAR* Cmd = FCommandLine::Get();
		if (!FParse::Value(Cmd, TEXT("-ScoreFile="), File) && !FParse::Value(Cmd, TEXT("-Keys="), Skip) && !FParse::Value(Cmd, TEXT("-Auto="), Skip) && !FParse::Value(Cmd, TEXT("-Shots="), Skip)) { File = TEXT("ScoreWide.txt"); Before = TEXT("Score.txt"); } // 街を4倍に広げてからの記録は別のファイルに残す
		FParse::Value(Cmd, TEXT("-OldScoreFile="), Before);
		if (!File.IsEmpty() && FPaths::IsRelative(File)) { File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / File); } // フォルダを書かなければ Saved の中
		if (!Before.IsEmpty() && FPaths::IsRelative(Before)) { Before = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / Before); }
		UE_LOGF(LogTemp, Display, "SMASH score file: %ls", *File);
		Board.Begin(File, Before, !FParse::Param(Cmd, TEXT("Free")));
	}
	MakeSky();
	CityNo = NextCity();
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
			SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(130).Visibility(EVisibility::HitTestInvisible)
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
	if (bAuto && FSlateApplication::IsInitialized()) { FSlateApplication::Get().RegisterInputPreProcessor(MakeShared<FBlockRealInput>()); }
	if (FParse::Value(Cmd, TEXT("-CamYaw="), TYaw)) { Yaw = TYaw; }
	SetMode(FParse::Param(Cmd, TEXT("Orbit")) ? EMode::Orbit : FParse::Param(Cmd, TEXT("KeyMode")) ? EMode::Keys : EMode::Mouse);
	if (FParse::Param(Cmd, TEXT("Tank"))) { SetRide(true); } // 確認用
	UE_LOGF(LogTemp, Display, "SMASH playable %.1fs after launch", FPlatformTime::Seconds() - GStartTime);
}

/** 坂の街と湾。平らな段を斜めの道でつなぎ、手前（y-）は海 */
void ASmashPawn::MakeGround()
{
	const TCHAR* Cube = TEXT("/Engine/BasicShapes/Cube.Cube");
	auto Box = [&](const FVector& Lo, const FVector& Hi, const FLinearColor& Color, bool bCollide)
	{
		AActor* A = SpawnShape(Cube, (Lo + Hi) / 2, (Hi - Lo) / 100, Color, bCollide);
		// とても大きい板は「ビルに隠れている」と誤って判定され、描かれないことがある。範囲を大きく見せて防ぐ
		if (Hi.X - Lo.X > 150000) { A->FindComponentByClass<UStaticMeshComponent>()->SetBoundsScale(4); }
		Keep.Add(A);
		return A;
	};
	const FLinearColor Grass(0.26f, 0.36f, 0.22f), Road(0.17f, 0.18f, 0.20f), Pad(0.40f, 0.39f, 0.37f), Water(0.05f, 0.30f, 0.45f), Steel(0.62f, 0.16f, 0.07f);
	const double Wide = City::Wide, Far = 90000, End = Far * 22; // End=低い所から眺めても、世界の端が見えない遠さ
	Box(FVector(-Far, -Far * 2, -3500), FVector(Far, City::Quay, City::SeaBed), Water, true); // 海底（見えない）
	Box(FVector(-End, -End, City::SeaZ - 3000), FVector(End, City::Quay + 10, City::SeaZ), Water, false); // 薄いと光の計算が狂って真っ黒になる
	for (int32 R = 0; R < City::Rows; ++R)
	{
		const double Y = City::RowY(R), Z = R * City::Step;
		const double Y0 = R == 0 ? City::Quay : Y - City::Flat, Y1 = R == City::Rows - 1 ? Far : Y + City::Flat;
		Box(FVector(-Far, Y0, -3500), FVector(Far, Y1, Z), Grass, true);
		Box(FVector(-Wide, Y0, Z), FVector(Wide, FMath::Min(Y1, Y + City::Flat), Z + 4), Road, false);
		// 左右と奥の、遠くの陸地（眺めるだけ）
		const double Next = R == City::Rows - 1 ? End : City::RowY(R + 1) - City::Flat;
		// 左右に分けて置くと、向きによって片方が描かれず、陸地に暗い穴があく。1枚で街の下まで通す
		Box(FVector(-End, Y0, -3500), FVector(End, Next, Z - 80), Grass, false); // とても大きいので、高さの誤差で道の上にかぶらないように下げる
		if (R == City::Rows - 1) { continue; }
		// 上の段への坂
		const double Run = City::RowGap - 2 * City::Flat, Len = FMath::Sqrt(Run * Run + City::Step * City::Step), Roll = FMath::RadiansToDegrees(FMath::Atan2(City::Step, Run));
		const FVector Mid(0, Y + City::RowGap / 2, Z + City::Step / 2);
		const FRotator Tilt(0, 0, -Roll);
		const FVector Up = Tilt.RotateVector(FVector::UpVector);
		// 斜面は芝で、縦の通りだけ舗装する
		for (int32 k = -1; k < FStreet::NumAve; ++k)
		{
			AActor* A = SpawnShape(Cube, k < 0 ? Mid - Up * 400 : Mid + FVector(FStreet::AveX(k), 0, 0), FVector(k < 0 ? Far / 50 : FStreet::AveHalf(k) / 50, Len / 100, k < 0 ? 8 : 0.08), k < 0 ? Grass : Road, k < 0);
			A->SetActorRotation(Tilt);
			if (k < 0) { A->FindComponentByClass<UStaticMeshComponent>()->SetBoundsScale(4); }
			Keep.Add(A);
		}
	}
	// 通りに囲まれた区画。少し高い歩道にする
	for (int32 R = 0; R < City::Rows; ++R) for (int32 k = 0; k + 1 < FStreet::NumAve; ++k)
	{
		const double Y = City::RowY(R), Z = R * City::Step;
		Box(FVector(FStreet::AveX(k) + FStreet::AveHalf(k), Y - FStreet::Curb, Z), FVector(FStreet::AveX(k + 1) - FStreet::AveHalf(k + 1), Y + FStreet::Curb, Z + 16), Pad, false);
	}
	// 湾にかかるつり橋と、向こう岸の丘（眺めるだけで壊れない）
	const double By = City::Quay - 19000, Deck = 1500, Pylon = 17000, Span = 16000, Tall = 8500;
	Box(FVector(-150000, By - 500, Deck), FVector(150000, By + 500, Deck + 250), Steel, false);
	auto Cable = [&](const FVector& A, const FVector& B, double Thick)
	{
		AActor* C = SpawnShape(Cube, (A + B) / 2, FVector(FVector::Dist(A, B) / 100, Thick, Thick), Steel, false);
		C->SetActorRotation((B - A).Rotation());
		Keep.Add(C);
	};
	for (int32 Side : { -1, 1 })
	{
		for (int32 k : { -1, 1 }) { Box(FVector(Side * Pylon - 220, By + k * 520 - 150, -2500), FVector(Side * Pylon + 220, By + k * 520 + 150, Tall), Steel, false); }
		for (double Z : { 3600.0, 5900.0, 8200.0 }) { Box(FVector(Side * Pylon - 150, By - 520, Z), FVector(Side * Pylon + 150, By + 520, Z + 350), Steel, false); }
	}
	auto Sag = [&](double X)
	{
		const double A = FMath::Abs(X);
		return A < Pylon ? 2100 + (Tall - 2100) * FMath::Square(A / Pylon) : FMath::Lerp(Tall, Deck, FMath::Min(1.0, (A - Pylon) / Span));
	};
	for (int32 k : { -1, 1 }) for (double X = -33000; X < 33000; X += 1100)
	{
		const double Y = By + k * 520;
		Cable(FVector(X, Y, Sag(X)), FVector(X + 1100, Y, Sag(X + 1100)), 1.6);
		Cable(FVector(X, Y, Deck), FVector(X, Y, Sag(X) + 1), 0.6);
		BridgeLamps.Add(FVector(X, Y + k * 90, Sag(X) + 110));
		BridgeLamps.Add(FVector(X + 550, Y + k * 60, Deck + 330));
	}
	for (const FVector4& H : Hills)
	{
		Keep.Add(SpawnShape(TEXT("/Engine/BasicShapes/Sphere.Sphere"), FVector(H.X, H.Y, City::SeaZ), FVector(H.Z / 50, H.Z / 80, H.W / 50), FLinearColor(0.20f, 0.33f, 0.24f), false));
	}
}

/** i番目の敷地。0〜7が海側の列で、番号が進むほど坂の上。真ん中に広い通りを空ける */
FVector ASmashPawn::Lot(int32 i)
{
	const int32 C = i % City::Cols, R = i / City::Cols;
	return FVector((C - (City::Cols - 1) * 0.5) * Spacing + (C < City::Cols / 2 ? -900 : 900), City::RowY(R), R * City::Step);
}

void ASmashPawn::MakeTypes()
{
	const FString Key = FString::Printf(TEXT("%d %f %f %f"), Tuning.Floors, Tuning.ElementStrength, Tuning.ShardStrength, Tuning.CrackSpread);
	if (Key == TypesKey) { return; }
	TypesKey = Key;
	const double T0 = FPlatformTime::Seconds();
	Types.Reset();
	const FVector Tank(170, 170, 290), Hut(230, 170, 150), Unit(110, 80, 60);
	const TArray<FDesign> Designs = {
		// 0 段々に細くなる高層（石灰岩）
		{ 26, 5, 4, FLinearColor(0.56f, 0.46f, 0.32f), 3, { { 8, 1, 1 }, { 22, 2, 1 } }, { { EForm::Hut, { 0, 0 }, Hut } } },
		// 1 ガラスの塔
		{ 32, 3, 3, FLinearColor(0.13f, 0.21f, 0.27f), 2, {}, { { EForm::Hut, { 0, 0 }, FVector(420, 420, 130) } }, false },
		// 2 赤れんがの集合住宅
		{ 12, 5, 4, FLinearColor(0.38f, 0.11f, 0.06f), 1, {}, { { EForm::Tank, { 620, 300 }, Tank }, { EForm::Hut, { -500, -250 }, Hut } } },
		// 3 クリーム色の中くらい
		{ 16, 3, 4, FLinearColor(0.60f, 0.52f, 0.38f), 1, {}, { { EForm::Tank, { -250, 450 }, Tank }, { EForm::Hut, { 200, -400 }, Hut } } },
		// 4 どっしりした事務所（階数は Tuning.ini の Floors）
		{ Tuning.Floors, 4, 4, FLinearColor(0.50f, 0.37f, 0.23f), 0, {}, { { EForm::Tank, { 450, -400 }, Tank }, { EForm::Hut, { -300, 250 }, Hut } } },
		// 5 とがった緑の屋根の塔
		{ 26, 4, 4, FLinearColor(0.42f, 0.25f, 0.14f), 3, { { 14, 1, 1 } }, { { EForm::Spire, { 0, 0 }, FVector(440, 440, 900) } } },
		// 6 低い店と住まい
		{ 6, 4, 3, FLinearColor(0.27f, 0.12f, 0.07f), 1, {}, { { EForm::Tank, { -450, 200 }, Tank }, { EForm::Hut, { 400, -150 }, Unit } } },
		// 7 白い板のようなビル
		{ 20, 5, 2, FLinearColor(0.62f, 0.62f, 0.60f), 0, {}, { { EForm::Hut, { 300, 0 }, Hut }, { EForm::Hut, { -500, 100 }, Unit } }, false },
		// 8 ひときわ高い段々の塔
		{ 36, 4, 4, FLinearColor(0.52f, 0.47f, 0.40f), 3, { { 12, 0, 1 }, { 23, 1, 1 } }, { { EForm::Spire, { 0, 0 }, FVector(330, 330, 1100) } } },
		// 9 黒っぽいガラスの板
		{ 24, 5, 2, FLinearColor(0.09f, 0.07f, 0.055f), 2, {}, { { EForm::Hut, { 0, 0 }, FVector(700, 280, 130) } }, false },
		// 10 石造りの中くらい
		{ 10, 5, 4, FLinearColor(0.60f, 0.54f, 0.44f), 3, { { 8, 1, 1 } }, { { EForm::Hut, { 200, 0 }, Hut } } },
		// 11 青緑のガラスの段々
		{ 18, 4, 4, FLinearColor(0.10f, 0.23f, 0.22f), 2, { { 10, 1, 1 } }, { { EForm::Hut, { 0, 0 }, FVector(300, 300, 130) } }, false },
		// 12 れんがの低い集合住宅
		{ 5, 5, 3, FLinearColor(0.42f, 0.16f, 0.09f), 1, {}, { { EForm::Tank, { 700, -200 }, Tank }, { EForm::Hut, { -400, 100 }, Unit } } },
		// 13 細い住まい
		{ 8, 3, 3, FLinearColor(0.52f, 0.44f, 0.33f), 1, {}, { { EForm::Tank, { -200, 200 }, Tank }, { EForm::Hut, { 300, -250 }, Unit } } },
		// 14 街で一番大きい、段々の巨大なビル（いつも軽い崩れ方にする。UTowerType::IsHuge）
		{ 36, 5, 4, FLinearColor(0.57f, 0.50f, 0.40f), 3, { { 17, 1, 0 }, { 28, 1, 1 } }, { { EForm::Hut, { 0, 0 }, FVector(520, 330, 260) } } } };
	TArray<FDesign> All = Designs;
	check(All.Num() == FLayout::FirstMark);
	for (int32 k = 0; k < FLayout::Themes; ++k) { FDesign D; D.Mark = k; All.Add(D); }
	for (const FDesign& D : All)
	{
		UTowerType* T = NewObject<UTowerType>(this);
		T->Make(Tuning, D);
		UE_LOGF(LogTemp, Display, "SMASH made type=%d elements=%d tons=%.0f", Types.Num(), T->Elements.Num(), T->Above[0] / 1000);
		Types.Add(T);
	}
	UE_LOGF(LogTemp, Display, "SMASH types %.2fs", FPlatformTime::Seconds() - T0);
}

int32 ASmashPawn::NextCity()
{
	// 自動確認では、指定がなければ今までと同じ街。続けて変えるときは次の種類で、次の時間帯
	const TCHAR* Cmd = FCommandLine::Get(); // bAuto は最初の街を建てた後に決まるので、ここでは引数を見る
	FString Skip; int32 Fixed = 0;
	const bool bGiven = FParse::Value(Cmd, TEXT("-City="), Fixed);
	const bool bRandom = FParse::Param(Cmd, TEXT("RandomCity")); // 確認用：自動確認でも、遊ぶときと同じ選び方をする
	if (!bRandom && (bGiven || FParse::Value(Cmd, TEXT("-Keys="), Skip) || FParse::Value(Cmd, TEXT("-Auto="), Skip) || FParse::Value(Cmd, TEXT("-Shots="), Skip)))
	{
		return CityNo < 0 ? Fixed : FLayout::Themes * (FLayout::Hours + (FLayout::Hour(CityNo) + 1) % FLayout::Hours) + (CityNo + 1) % FLayout::Themes;
	}
	int32 No = 0;
	do { No = 1 + (int32)((FDateTime::Now().GetTicks() / 10 + FMath::RandHelper(1 << 20)) % 1000003); } while (Recent.Contains(No % FLayout::Themes) || (CityNo > 0 && FLayout::Hour(No) != (FLayout::Hour(CityNo) + 1) % FLayout::Hours)); // 街が変わるたびに、昼・夕暮れ・夜と進む
	Recent.Add(No % FLayout::Themes);
	if (Recent.Num() > 5) { Recent.RemoveAt(0); }
	return No;
}

void ASmashPawn::Announce(const FString& Words)
{
	BannerText = Words; BannerLeft = 3.5f;
}

void ASmashPawn::ResetTower()
{
	const double T0 = FPlatformTime::Seconds();
	Replay.Clear();
	for (FMissile& M : Missiles) { if (M.Actor) { M.Actor->Destroy(); } }
	Missiles.Reset();
	for (FCluster& C : Clusters) { if (C.Actor) { C.Actor->Destroy(); } }
	Clusters.Reset();
	for (FOrbit& O : Orbits) { O.Age = 99; }
	UpdateOrbits(0);
	Seconds.Reset();
	for (FBeam& B : Beams) { B.Age = 99; }
	UpdateBeams(0);
	Dust.Clear();
	Street.Reset();
	for (ATower* T : Towers) { T->Destroy(); }
	Towers.Reset(); Star = nullptr; Stars.Reset();
	if (bAuto) { int32 Seed = 1; FParse::Value(FCommandLine::Get(), TEXT("-Seed="), Seed); FMath::RandInit(Seed); }
	Tuning = FTuning();
	Tuning.Load();
	MakeTypes();
	TArray<double> Tons;
	for (const UTowerType* T : Types) { Tons.Add(FMath::RoundToDouble(T->Above[0] / 1000)); }
	{
		static bool bFirst = true; int32 Many = 0;
		if (bFirst && FParse::Value(FCommandLine::Get(), TEXT("-CityCheck="), Many)) { FLayout::Check(Many, Tons); }
		bFirst = false;
	}
	const FLayout Map = FLayout::Make(CityNo);
	int32 Hour = FLayout::Hour(CityNo);
	FParse::Value(FCommandLine::Get(), TEXT("-Hour="), Hour); // 確認用
	Hour = FMath::Clamp(Hour, 0, FLayout::Hours - 1);
	SetHour(Hour);
	const TArray<int32>& Plan = Map.Type;
	int32 Num = Plan.Num();
	FParse::Value(FCommandLine::Get(), TEXT("-Towers="), Num);
	City::ClearRubble();
	ATower::All.Reset();
	for (UInstancedStaticMeshComponent* C : Shells) { C->GetOwner()->Destroy(); }
	Shells.Reset();
	for (UTowerType* T : Types)
	{
		AActor* A = GetWorld()->SpawnActor<AActor>();
		UInstancedStaticMeshComponent* C = NewObject<UInstancedStaticMeshComponent>(A);
		A->SetRootComponent(C);
		C->SetMobility(EComponentMobility::Movable);
		C->SetStaticMesh(T->Shell);
		C->SetCollisionProfileName(TEXT("NoCollision"));
		C->SetNumCustomDataFloats(2); // 壁の色合い、窓明かり
		C->RegisterComponent();
		Shells.Add(C);
	}
	const bool bShell = !FParse::Param(FCommandLine::Get(), TEXT("NoShell")); // 確認用：はじめから本物だけで描く
	for (int32 k = 0; k < Plan.Num(); ++k)
	{
		// 見始めるビル（坂の一番上の列）から順に建てる
		const int32 i = (k + City::Rows * City::Cols - City::Cols / 2 + 1) % Plan.Num();
		if (Towers.Num() >= Num) { break; }
		if (Plan[i] < 0) { continue; } // 公園と運河
		const FVector At = FLayout::IsWide(Plan[i]) ? (Lot(i) + Lot(i + 1)) / 2 : Lot(i);
		ATower* T = GetWorld()->SpawnActor<ATower>(At, FRotator::ZeroRotator);
		if (Types[Plan[i]]->IsMark()) { Stars.Add(T); UE_LOGF(LogTemp, Display, "SMASH mark %ls at=(%.0f,%.0f)", Types[Plan[i]]->Name, At.X, At.Y); if (Plan[i] == FLayout::FirstMark + CityNo % FLayout::Themes) { Star = T; } }
		T->Build(Types[Plan[i]], Tuning);
		T->Paint(Map.Shade[i]);
		T->SetLit(Lit);
		if (bShell)
		{
			UInstancedStaticMeshComponent* C = Shells[Plan[i]];
			const int32 n = C->AddInstance(FTransform(At), true);
			C->SetCustomDataValue(n, 0, Map.Shade[i], true);
			C->SetCustomDataValue(n, 1, Lit, true);
			T->HideBehind(C, n);
		}
		Towers.Add(T);
		ATower::All.Add(T);
	}
	Tower = Star ? Star.Get() : Towers[0].Get();
	// 公園（芝と木、ところどころに池）と運河
	for (AActor* A : Parks) { if (A) { A->Destroy(); } }
	Parks.Reset();
	TArray<FVector> Green;
	for (int32 i = 0; i < Plan.Num(); ++i)
	{
		if (Plan[i] >= 0 || Plan[i] == FLayout::Taken) { continue; }
		const FVector P = Lot(i);
		const bool bWater = Plan[i] == FLayout::Water;
		Parks.Add(SpawnShape(TEXT("/Engine/BasicShapes/Cube.Cube"), P + FVector(0, 0, 14), FVector(28.6, 21.8, 0.1), bWater ? FLinearColor(0.05f, 0.30f, 0.45f) : FLinearColor(0.20f, 0.36f, 0.13f), false));
		if (bWater) { continue; }
		Green.Add(P);
		if (i % 3 == 0) { Parks.Add(SpawnShape(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"), P + FVector(i % 2 ? 250 : -250, 60, 18), FVector(10, 6.5, 0.1), FLinearColor(0.06f, 0.30f, 0.42f), false)); }
	}
	Street.SetParks(Green);
	TArray<FBox2D> Squares;
	for (ATower* X : Stars) for (const FPad& P : X->Kind().Pads)
	{
		const FVector At = X->GetActorLocation() + P.At;
		Parks.Add(SpawnShape(P.bRound ? TEXT("/Engine/BasicShapes/Cylinder.Cylinder") : TEXT("/Engine/BasicShapes/Cube.Cube"), At, P.Half / 50, P.Color, false));
		Squares.Add(FBox2D(FVector2D(At - P.Half), FVector2D(At + P.Half)).ExpandBy(120));
	}
	Street.Clear(Squares);
	LastReleased = 0; Rumble = 0;
	SeenSnaps = 0; AutoSlowLeft = AutoSlowWait = 0;
	Chain = 0; BannerLeft = 0;
	Board.Reset(CityNo > 0 ? CityNo % FLayout::Themes : -1);
	if (CityNo != SeenCity && CityNo > 0)
	{
		StartRing(); // 新しい街は、どこに高いビルがあるか見渡せる所から始める
		static const TCHAR* When[FLayout::Hours] = { TEXT("昼"), TEXT("夕暮れ"), TEXT("夜") };
		Announce(FString::Printf(TEXT("%s（%s）"), Map.Name, When[Hour]) + (Star ? FString::Printf(TEXT("\n目玉は %s など%dつ"), Star->Kind().Name, Stars.Num()) : FString()));
	}
	SeenCity = CityNo;
	Drive.bPlaced = false;
	if (bTank) { SetRide(true); } else { ShowRide(false); }
	// 建て直した壁の中に閉じ込められないように、ビルの外へ出す
	for (ATower* T : Towers)
	{
		if (FVector::DistSquared2D(HeliPos, T->GetActorLocation()) < FMath::Square(2000) && HeliPos.Z < T->GetActorLocation().Z + T->Height() + 300)
		{
			HeliPos.Z = T->GetActorLocation().Z + T->Height() + 1200; HeliVel = FVector::ZeroVector;
		}
	}
	UE_LOGF(LogTemp, Display, "SMASH reset city=%d %ls hour=%d towers=%d %.2fs", CityNo, Map.Name, Hour, Towers.Num(), FPlatformTime::Seconds() - T0);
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

static constexpr float BeamHold = 1.6f, BeamHead0 = 5000; // 光が出続ける秒数（音の MakeLaser と合わせる）、根もとの細い部分の長さ

void ASmashPawn::Fire(const FVector& From, const FVector& Dir)
{
	if (Board.Now() == FScoreBoard::EWeapon::Laser && Beams.Num() && Beams.Last().Age < BeamHold) { return; } // 光が出ている間は、次を撃てない
	if (Board.Now() == FScoreBoard::EWeapon::Cluster && Clusters.Num()) { return; } // 上がっている間も、次のクラスターは撃てない
	if (Board.Now() == FScoreBoard::EWeapon::Orbit && Orbits.Num()) { return; } // 柱が消えるまで、次は撃てない
	FScoreBoard::EWeapon Weapon;
	if (!Board.Spend(Weapon)) { return; }
	Replay.Shot();
	if (Weapon == FScoreBoard::EWeapon::Laser) { FireLaser(From, Dir); return; }
	if (Weapon == FScoreBoard::EWeapon::Cluster) { FireCluster(From, Dir); return; }
	if (Weapon == FScoreBoard::EWeapon::Orbit) { FireOrbit(From, Dir); return; }
	FMissile M;
	M.Pos = From;
	M.Vel = Dir * Tuning.MissileSpeed * (bTank ? 2 : 1); // 砲弾は速い
	M.Trail = From;
	M.Actor = SpawnMesh(bTank ? ShellMesh : MissileMesh);
	if (bTank) { MuzzleBlast(From, Dir); }
	M.Actor->SetActorLocationAndRotation(From, Dir.Rotation());
	Sound->Play(ESmash::Launch, Tuning.Volume * 0.5f);
	Keep.Add(M.Actor);
	Replay.AddProp(M.Actor);
	Missiles.Add(M);
	if (bAuto) { UE_LOGF(LogTemp, Display, "SMASH fire t=%.2f", AutoTime); }
}

static constexpr float RiseTime = 1.5f, BombFall = 6000; // 上がって分かれるまでの秒数、子爆弾が落ちる加速

void ASmashPawn::FireCluster(const FVector& From, const FVector& Dir)
{
	FCluster C;
	C.Target = Mark(From, Dir);
	const FVector Ahead = (C.Target - From).GetSafeNormal2D();
	// 分かれる高さ：まわりのビルより上で、画面の上のほうに見える高さ
	double Low = C.Target.Z + 3000;
	for (ATower* X : Towers) { if (FVector::DistXY(X->GetActorLocation(), C.Target) < Tuning.ClusterWide) { Low = FMath::Max(Low, X->GetActorLocation().Z + X->Height() + 900.0); } }
	const FVector Eye = Camera->GetComponentLocation();
	const double Up = FMath::DegreesToRadians(Camera->GetComponentRotation().Pitch + 12.5); // 縦の視野は上下16度ずつ
	const double See = Eye.Z + FVector::DistXY(Eye, C.Target) * FMath::Tan(Up);
	const FVector Split = FVector(C.Target.X, C.Target.Y, FMath::Clamp(See, Low, Low + 9000)) - Ahead * 1500;
	const double Climb = FMath::Max(5000.0, Split.Z - From.Z);
	C.Path[0] = From; C.Path[1] = From + Ahead * 1200 + FVector(0, 0, Climb * 1.1); C.Path[2] = Split - Ahead * 4000 + FVector(0, 0, 5500); C.Path[3] = Split;
	C.Trail = From;
	C.Actor = SpawnMesh(MissileMesh);
	C.Actor->SetActorLocationAndRotation(From, FRotator(80, Dir.Rotation().Yaw, 0));
	C.Actor->SetActorScale3D(FVector(1.7));
	Keep.Add(C.Actor);
	Replay.AddProp(C.Actor);
	Clusters.Add(C);
	Sound->Play(ESmash::Launch, Tuning.Volume * 0.8f);
	UE_LOGF(LogTemp, Display, "SMASH cluster t=%.2f split=%.0f see=%.0f low=%.0f", AutoTime, Split.Z, See, Low);
}

void ASmashPawn::UpdateClusters(float Dt)
{
	for (int32 i = Clusters.Num() - 1; i >= 0; --i)
	{
		FCluster& C = Clusters[i];
		const FVector Was = C.Actor->GetActorLocation();
		C.Age += Dt;
		const double T = FMath::Min(1.f, C.Age / RiseTime), U = 1 - T;
		const FVector Pos = C.Path[0] * U * U * U + C.Path[1] * 3 * U * U * T + C.Path[2] * 3 * U * T * T + C.Path[3] * T * T * T;
		const FVector Way = (Pos - Was).GetSafeNormal();
		C.Actor->SetActorLocationAndRotation(Pos, Way.Rotation());
		// 速いので、1コマで進んだ間を埋めて、途切れない煙の筋にする
		for (const FVector Step = (Pos - C.Trail).GetSafeNormal() * 230; FVector::Dist(Pos, C.Trail) > 230; )
		{
			C.Trail += Step;
			Dust.Add(C.Trail - Way * 450, -Way * 300 + FMath::VRand() * 50, 430, 260, 2.4f, 1, 1.3f, 0.05f);
		}
		if (T < 1) { continue; }

		// 分かれる。立っているビルを近い順に狙い、余りは散らして落とす
		TArray<ATower*> Near; double Used = 1;
		for (double Reach : { 1.0, 2.0 }) // 範囲に立っているビルが少なければ、2倍まで広げて探す
		{
			Near.Reset();
			for (ATower* X : Towers) { if (!X->HasFallen() && FVector::DistXY(X->GetActorLocation(), C.Target) < Tuning.ClusterWide * Reach) { Near.Add(X); } }
			Used = Reach;
			if (Near.Num() >= 4) { break; }
		}
		Near.Sort([&](const ATower& A, const ATower& B) { return FVector::DistSquaredXY(A.GetActorLocation(), C.Target) < FVector::DistSquaredXY(B.GetActorLocation(), C.Target); });
		const int32 Num = FMath::RoundToInt32(Tuning.ClusterCount);
		for (int32 k = 0; k < Num; ++k)
		{
			const bool bRoof = k < Near.Num() * 2;
			FVector Spot;
			if (bRoof)
			{
				ATower* X = Near[k % Near.Num()];
				const FVector2D Half = X->HalfAt(X->Height() * 0.9);
				const double Off = k < Near.Num() ? 0.25 : 0.8; // 2周目は端のほうへ
				Spot = X->GetActorLocation() + FVector(Half.X * FMath::FRandRange(-Off, Off), Half.Y * FMath::FRandRange(-Off, Off), X->Height());
			}
			else
			{
				const double A = FMath::FRand() * 2 * PI, R = Tuning.ClusterWide * FMath::Sqrt(FMath::FRand());
				Spot = C.Target + FVector(FMath::Cos(A) * R, FMath::Sin(A) * R, 0);
				Spot.Z = City::Surface(Spot.Y);
			}
			const double Fly = 0.95 + 0.085 * k;
			FMissile M;
			M.Pos = M.Trail = Pos;
			M.Vel = (Spot - Pos) / Fly + FVector(0, 0, 0.5 * BombFall * Fly);
			M.bBomb = true; M.bMain = k < Near.Num();
			M.Actor = SpawnMesh(MissileMesh);
			M.Actor->SetActorLocationAndRotation(Pos, M.Vel.Rotation());
			M.Actor->SetActorScale3D(FVector(0.9));
			Keep.Add(M.Actor);
			Replay.AddProp(M.Actor);
			Missiles.Add(M);
		}
		for (int32 k = 0; k < 40; ++k) { Dust.Spark(Pos, FMath::VRand() * FMath::FRandRange(2500.f, 7000.f), 0.8f); }
		for (int32 k = 0; k < 14; ++k) { const FVector V = FMath::VRand(); Dust.Add(Pos + V * 200, V * 900, 400, 900, 1.4f, 1, 0.8f, FMath::FRandRange(0.3f, 0.8f)); }
		Sound->Play(ESmash::Boom, Tuning.Volume * 0.3f, 5000);
		Sound->Play(ESmash::Fall, Tuning.Volume);
		UE_LOGF(LogTemp, Display, "SMASH split t=%.2f towers=%d bombs=%d reach=%.0f", AutoTime, Near.Num(), Num, Used);
		Keep.Remove(C.Actor);
		C.Actor->Destroy();
		Clusters.RemoveAt(i);
	}
}

FVector ASmashPawn::Mark(const FVector& From, const FVector& Dir) const
{
	const FVector End = From + Dir * AimReach;
	float T = 2; Trace(From, End, T);
	return FMath::Lerp(From, End, FMath::Min3(1.0, (double)T, HitGround(From, End)));
}

static constexpr float AimTime = 1.6f, PillarHold = 2.4f, RingTime = 2.4f; // 狙いを定める秒数、柱が立っている秒数（どちらも音の MakeOrbit と合わせる）、衝撃波が広がりきる秒数

void ASmashPawn::FireOrbit(const FVector& From, const FVector& Dir)
{
	FOrbit O;
	O.Target = Mark(From, Dir);
	O.Target.Z = City::Surface(O.Target.Y);
	const FLinearColor Colors[] = { FLinearColor(1, 0.35f, 0.08f), FLinearColor(1, 0.92f, 0.72f), FLinearColor(1, 0.50f, 0.10f), FLinearColor(0.85f, 0.20f, 0.05f) };
	for (int32 k = 0; k < 6; ++k)
	{
		AActor* A = SpawnShape(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"), O.Target, FVector(0.01), FLinearColor::White, false);
		UStaticMeshComponent* C = Cast<AStaticMeshActor>(A)->GetStaticMeshComponent();
		UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(PillarPaint, A);
		M->SetVectorParameterValue(TEXT("Color"), Colors[FMath::Max(0, k - 2)]);
		M->SetScalarParameterValue(TEXT("Power"), 0);
		C->SetMaterial(0, M);
		C->SetCastShadow(false);
		O.Beam[k] = A; O.Paint[k] = M;
		Replay.AddProp(A);
	}
	for (ATower* X : Towers) { if (FVector::DistXY(X->GetActorLocation(), O.Target) < Tuning.OrbitWide) { O.Ahead.Add(X); } }
	UE_LOGF(LogTemp, Display, "SMASH orbit t=%.2f towers=%d", AutoTime, O.Ahead.Num());
	Orbits.Add(O);
	Sound->Play(ESmash::Orbit, Tuning.Volume);
}

void ASmashPawn::SetRod(AActor* A, UMaterialInstanceDynamic* M, const FVector& P, const FVector& Q, double Radius, float Power)
{
	if (!A || !M) { return; }
	const FVector Way = (Q - P).GetSafeNormal();
	A->SetActorLocationAndRotation((P + Q) / 2, FRotationMatrix::MakeFromZ(Way).ToQuat());
	A->SetActorScale3D(FVector(Radius / 50, Radius / 50, FVector::Dist(P, Q) / 100));
	M->SetScalarParameterValue(TEXT("Power"), Power);
	M->SetVectorParameterValue(TEXT("Axis"), FLinearColor(Way.X, Way.Y, Way.Z, 0));
}

void ASmashPawn::UpdateOrbits(float Dt)
{
	for (int32 i = Orbits.Num() - 1; i >= 0; --i)
	{
		FOrbit& O = Orbits[i];
		O.Age += O.Age < AimTime + PillarHold ? Dt : FMath::Max<float>(Dt, FApp::GetDeltaTime()); // 余韻はスロー中も音と同じ速さで消える
		const float S = O.Age - AimTime, After = FMath::Max(0.f, S - PillarHold);
		if (After > 2.8f)
		{
			for (TWeakObjectPtr<AActor>& A : O.Beam) { if (A.IsValid()) { A->Destroy(); } }
			Orbits.RemoveAt(i);
			continue;
		}
		const FVector Sky = FVector(0, 0, 70000), Foot = O.Target - FVector(0, 0, 100);
		// 狙い：3本の細い光が、回りながら真ん中へ集まる
		const float U = FMath::Clamp(O.Age / AimTime, 0.f, 1.f);
		for (int32 k = 0; k < 3; ++k)
		{
			const double A = k * 2 * PI / 3 + 5 * U * U, R = 5200 * FMath::Square(1 - U);
			const FVector P = Foot + FVector(FMath::Cos(A) * R, FMath::Sin(A) * R, 0);
			SetRod(O.Beam[k].Get(), O.Paint[k].Get(), P + Sky, P, 70 + 60 * U, S < 0 ? FMath::Min(1.f, O.Age * 5) * (1.6f + 3 * U) : 0);
		}
		if (S < 0) { continue; }

		// 柱：一気に太くなり、立ち続け、芯から先に細くなって消える
		const float Rise = FMath::Min(1.f, S / 0.09f), Burst = 1 + 0.5f * FMath::Exp(-S * 5), Breath = 1 + 0.03f * FMath::Sin(S * 19);
		const float Radius[] = { 620, 1500, 2900 }, Peak[] = { 4, 1.5f, 0.38f }, Tail[] = { 0.8f, 1.7f, 2.8f }, Shrink[] = { 0.95f, 0.65f, -0.2f };
		for (int32 k = 0; k < 3; ++k)
		{
			const float K = FMath::Min(1.f, After / Tail[k]);
			SetRod(O.Beam[k + 3].Get(), O.Paint[k + 3].Get(), Foot + Sky, Foot, Radius[k] * Rise * Burst * Breath * (1 - Shrink[k] * FMath::Sqrt(K)), Peak[k] * Rise * FMath::Square(1 - K));
		}
		if (!O.bStruck)
		{
			O.bStruck = true;
			// 落ちた所を照らす光。画面全体は光らせない
			AActor* Lamp = GetWorld()->SpawnActor<AActor>();
			UPointLightComponent* L = NewObject<UPointLightComponent>(Lamp);
			Lamp->SetRootComponent(L);
			L->SetMobility(EComponentMobility::Movable);
			L->bUseInverseSquaredFalloff = false;
			L->LightFalloffExponent = 3;
			L->SetIntensity(12); L->SetAttenuationRadius(15000); L->SetLightColor(FLinearColor(1, 0.62f, 0.28f)); L->SetCastShadows(false);
			L->RegisterComponent();
			Lamp->SetActorLocation(O.Target + FVector(0, 0, 5000));
			Flashes.Add({ Lamp, 0, 12, 4.2f });
			Replay.AddProp(Lamp);
			for (int32 k = 0; k < 70; ++k) { Dust.Spark(O.Target + FVector(0, 0, FMath::FRandRange(200.f, 6000.f)), (FMath::VRand() + FVector(0, 0, 0.5)) * FMath::FRandRange(3000.f, 9000.f), 1.5f); }
		}

		// 衝撃波：届いた順に、真ん中は上から下まで砕き、外側は外へ倒す
		const float Before = O.Ring;
		O.Ring = Tuning.OrbitWide * FMath::Min(1.f, FMath::Pow(S / RingTime, 0.75f));
		if (O.Ring <= Before) { continue; }
		for (int32 k = O.Ahead.Num() - 1; k >= 0; --k)
		{
			ATower* X = O.Ahead[k].Get();
			if (!X) { O.Ahead.RemoveAtSwap(k); continue; }
			const FVector Base = X->GetActorLocation(), Out = (Base - O.Target).GetSafeNormal2D();
			const double Far = FVector::DistXY(Base, O.Target);
			if (Far > O.Ring) { continue; }
			O.Ahead.RemoveAtSwap(k);
			// 柱のそばは、砕けずに溶ける。柱から遠いほど遅れて始まる
			if (Far < Tuning.MeltWide && !X->IsBusy() && X->Melt(Far / Tuning.MeltWide * 0.25f, O.Target))
			{
				if (!O.bMelting) { O.bMelting = true; Sound->Play(ESmash::Melt, Tuning.Volume); }
				X->bShot = true; continue;
			}
			if (!X->IsBusy()) { X->GoLight(); }
			X->bShot = true;
			X->Thaw(FBox::BuildAABB(Base, FVector(3000, 3000, 20000)));
			if (Far < 3600) { X->Blast(Base + FVector(0, 0, X->Height()), FVector(0, 0, -1), 1.3f, 1.5f, X->Height()); continue; }
			const float Weak = Far / Tuning.OrbitWide; // 遠いほど弱い
			const FVector Face = Base - Out * X->Depth(Out, Base.Z + 500) * 0.3;
			X->Blast(Face + FVector(0, 0, X->Height() * 0.22), Out, 1.2f, 1.5f - 0.4f * Weak);
			X->Blast(Face + FVector(0, 0, X->Height() * 0.62), Out, 1.4f, 1.2f - 0.4f * Weak);
		}
		// 地面を走る土煙の輪
		const int32 Num = FMath::Min(24, FMath::CeilToInt32((O.Ring - Before) / 90));
		for (int32 k = 0; k < Num && Tuning.Dust > 0; ++k)
		{
			const double A = FMath::FRand() * 2 * PI;
			const FVector Out(FMath::Cos(A), FMath::Sin(A), 0);
			FVector P = O.Target + Out * FMath::FRandRange(Before, O.Ring);
			P.Z = City::Surface(P.Y) + FMath::FRandRange(150.f, 700.f);
			Dust.Add(P, Out * FMath::FRandRange(1200.f, 2600.f) + FVector(0, 0, FMath::FRandRange(200.f, 900.f)), 900, FMath::FRandRange(900.f, 1500.f), 3.2f, 0.9f * Tuning.Dust, 0.95f, FMath::FRand() < 0.25f ? 0.5f : 0.f);
		}
		Street.Kick(O.Target, O.Ring, 3000);
	}
}

void ASmashPawn::FireLaser(const FVector& From, const FVector& Dir)
{
	FVector End = From + Dir * AimReach;
	const double Tg = HitGround(From, End);
	if (Tg <= 1) { End = FMath::Lerp(From, End, Tg); }
	// 太い光なので、まわりの4本の線も合わせて、触れるビルを探す
	const FVector Side = (Dir ^ FVector::UpVector).GetSafeNormal(), Up = Side ^ Dir;
	struct FHit { float T; ATower* X; };
	TArray<FHit> Hits;
	const double Wide = Tuning.BlastRadius * Tuning.LaserSize * 0.5;
	for (ATower* X : Towers)
	{
		float Best = 2, T;
		for (const FVector& O : { FVector::ZeroVector, Side * Wide, Side * -Wide, Up * Wide, Up * -Wide }) { if (X->Trace(From + O, End + O, T)) { Best = FMath::Min(Best, T); } }
		if (Best <= 1) { Hits.Add({ Best, X }); }
	}
	Hits.Sort([](const FHit& A, const FHit& B) { return A.T < B.T; });
	const double Full = FVector::Dist(From, End);
	for (int32 i = 0; i < Hits.Num(); ++i)
	{
		const FVector P = FMath::Lerp(From, End, (double)Hits[i].T);
		const float Length = FMath::Max(100.0, FMath::Min3(Hits[i].X->Depth(Dir, P.Z), Full - FVector::Dist(From, P), 6000.0));
		// 光が出ている間、3回に分けて焼き広げる
		const float When[] = { 0, 0.5f, 1.05f }, Size[] = { 0.55f, 0.8f, 1 };
		for (int32 k = 0; k < 3; ++k) { Seconds.Add({ 0.06f + i * 0.07f + When[k], Hits[i].X, P, Dir, Length, Tuning.LaserSize * Size[k], k == 0 }); }
		// 光が消えるころ、貫いたビルが手前から順に、下の階で大きく爆発する
		const FVector Foot = Hits[i].X->GetActorLocation();
		if (P.Z - Foot.Z > 2500) { Seconds.Add({ BeamHold + 0.1f + i * 0.16f, Hits[i].X, FVector(Foot.X, Foot.Y, Foot.Z + (P.Z - Foot.Z) * 0.35), Dir, 0, 1.5f }); }
	}
	if (Tg <= 1) { Street.Kick(End, Tuning.BlastRadius * 1.6, 2600); Burn(End, Dir, true); }
	FBeam B;
	B.From = From; B.End = End;
	B.Pin = Hits.Num() ? FMath::Lerp(From, End, (double)Hits[0].T) : End;
	B.bFollow = Mode != EMode::Orbit && FVector::Dist(From, HeliPos) < 1000;
	B.Muzzle = HeliRot.UnrotateVector(From - HeliPos);
	if (const APlayerController* PC = Cast<APlayerController>(GetController())) { B.Reach = FVector::Dist(PC->PlayerCameraManager->GetCameraLocation(), AimAt); }
	B.Ground = End; B.Wait = 0.15f;
	for (const FHit& H : Hits) { B.Cuts.Add({ H.X, FMath::Lerp(From, End, (double)H.T), 1 }); }
	const FLinearColor Colors[] = { FLinearColor(0.80f, 0.96f, 1), FLinearColor(0.04f, 0.46f, 1), FLinearColor(0.03f, 0.16f, 0.9f) };
	for (int32 k = 0; k < 6; ++k)
	{
		AActor* A = k < 3 ? SpawnMesh(BeamHead) : SpawnShape(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"), From, FVector(1), FLinearColor::White, false);
		UStaticMeshComponent* C = Cast<AStaticMeshActor>(A)->GetStaticMeshComponent();
		UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(BeamPaint, A);
		M->SetVectorParameterValue(TEXT("Color"), Colors[k % 3]);
		M->SetScalarParameterValue(TEXT("Power"), 0);
		C->SetMaterial(0, M);
		C->SetCastShadow(false);
		(k < 3 ? B.Head[k] : B.Body[k - 3]) = A;
		Replay.AddProp(A);
		B.Paint[k] = M;
	}
	Beams.Add(B);
	Sound->Play(ESmash::Laser, Tuning.Volume);
	UE_LOGF(LogTemp, Display, "SMASH laser towers=%d t=%.2f", Hits.Num(), AutoTime);
}

void ASmashPawn::SweepBeam(FBeam& B, float Dt)
{
	APlayerController* PC = Cast<APlayerController>(GetController());
	FVector2D Mouse = LastMouse;
	if (PC && Mode == EMode::Keys) { int32 W, H; PC->GetViewportSize(W, H); Mouse = FVector2D(W, H) / 2; }
	FVector At, Look;
	if (!PC || Tuning.LaserSweep <= 0 || !PC->DeprojectScreenPositionToWorld(Mouse.X, Mouse.Y, At, Look)) { return; }
	// カーソルの先の、撃ったときと同じ遠さの所を追う（手前の屋根と奥の地面の間で、狙いが飛ばないように）
	const FVector Dir = FMath::VInterpNormalRotationTo((B.End - B.From).GetSafeNormal(), (At + Look * B.Reach - B.From).GetSafeNormal(), Dt, Tuning.LaserSweep);
	B.Pin = B.From + Dir * FVector::Dist(B.From, B.Pin);
	B.End = B.From + Dir * AimReach;
	const double Tg = HitGround(B.From, B.End);
	if (Tg <= 1) { B.End = FMath::Lerp(B.From, B.End, Tg); }

	B.Wait -= Dt;
	if (B.Wait > 0) { return; }
	B.Wait = 0.05f;
	const double Wide = Tuning.BlastRadius * Tuning.LaserSize, Full = FVector::Dist(B.From, B.End);
	struct FHit { float T; ATower* X; };
	TArray<FHit> Hits;
	for (ATower* X : Towers) { float T; if (X->Trace(B.From, B.End, T, true)) { Hits.Add({ T, X }); } }
	Hits.Sort([](const FHit& A, const FHit& C) { return A.T < C.T; });
	int32 Now = 0;
	for (const FHit& H : Hits)
	{
		if (Now >= 3 || B.Burns >= 40) { break; } // 一度にたくさん壊すと重いので、残りは次の回に焼く
		const FVector P = FMath::Lerp(B.From, B.End, (double)H.T);
		FBeam::FCut* Cut = B.Cuts.FindByPredicate([&](const FBeam::FCut& C) { return C.X == H.X; });
		if (Cut && (Cut->Num >= 3 || FVector::VectorPlaneProject(P - Cut->At, Dir).Size() < Wide * 0.8)) { continue; } // さっき焼いた所からまだ離れていない
		const bool bNew = !Cut;
		if (bNew) { B.Cuts.Add({ H.X, P, 1 }); } else { Cut->At = P; ++Cut->Num; }
		const float Length = FMath::Max(100.0, FMath::Min3(H.X->Depth(Dir, P.Z), Full - FVector::Dist(B.From, P), 6000.0));
		Seconds.Add({ 0.02f + Now * 0.02f, H.X, P, Dir, Length, Tuning.LaserSize * 0.85f, bNew });
		// 焼いた少し後に下の階も爆発して、通った順に崩れていく
		const FVector Foot = H.X->GetActorLocation();
		if (bNew && P.Z - Foot.Z > 2500) { Seconds.Add({ 0.6f, H.X, FVector(Foot.X, Foot.Y, Foot.Z + (P.Z - Foot.Z) * 0.35), Dir, 0, 1.1f }); }
		++Now; ++B.Burns;
		UE_LOGF(LogTemp, Display, "SMASH sweep age=%.2f new=%d burns=%d", B.Age, bNew, B.Burns);
	}
	// 光の先が地面をなぞった跡
	if (Tg <= 1 && FVector::Dist(B.End, B.Ground) > 900) { B.Ground = B.End; Street.Kick(B.End, Tuning.BlastRadius * 1.3, 2300); Burn(B.End, Dir, false); }
}

void ASmashPawn::UpdateBeams(float Dt)
{
	for (int32 i = Beams.Num() - 1; i >= 0; --i)
	{
		FBeam& B = Beams[i];
		B.Age += B.Age < BeamHold ? Dt : FMath::Max<float>(Dt, FApp::GetDeltaTime()); // 余韻はスロー中も音と同じ速さで消える
		const float After = FMath::Max(0.f, B.Age - BeamHold);
		if (After > 2.4f)
		{
			for (int32 k = 0; k < 3; ++k) { if (B.Head[k].IsValid()) { B.Head[k]->Destroy(); } if (B.Body[k].IsValid()) { B.Body[k]->Destroy(); } }
			Beams.RemoveAt(i);
			continue;
		}
		// 消えきるまで、ヘリが動いても発射口から出続ける
		const FVector Way0 = (B.End - B.From).GetSafeNormal();
		if (B.bFollow) { B.From = HeliPos + HeliRot.RotateVector(B.Muzzle); B.End = B.From + Way0 * AimReach; }
		if (B.bFollow && After <= 0 && Tuning.LaserSweep > 0) { SweepBeam(B, Dt); }
		else if (B.bFollow)
		{
			// 消えていく間は、最後に指した所のまま
			FVector Way = Way0;
			const FVector To = (B.Pin - B.From).GetSafeNormal();
			if ((To | HeliRot.Vector()) > 0.3) { Way = To; } // 追い越したら、後ろへは向けずにそのままの向きで
			B.End = B.From + Way * AimReach;
			const double Tg = HitGround(B.From, B.End);
			if (Tg <= 1) { B.End = FMath::Lerp(B.From, B.End, Tg); }
		}
		const FVector Dir = (B.End - B.From).GetSafeNormal();
		const double Full = FVector::Dist(B.From, B.End), Neck = FMath::Min<double>(BeamHead0, Full * 0.6);
		const float Rise = FMath::Min(1.f, B.Age / 0.10f), Burst = 1 + 0.35f * FMath::Exp(-B.Age * 7), Breath = 1 + 0.04f * FMath::Sin(B.Age * 21);
		const float Radius[] = { 190, 520, 1050 }, Peak[] = { 6, 1.7f, 0.42f }, Tail[] = { 0.7f, 1.5f, 2.4f }, Shrink[] = { 0.92f, 0.6f, -0.25f };
		for (int32 k = 0; k < 3; ++k)
		{
			if (!B.Head[k].IsValid() || !B.Body[k].IsValid()) { continue; }
			// 芯から先に細くなって消え、青いもやが最後まで残る
			const float K = FMath::Min(1.f, After / Tail[k]);
			const double Wide = Radius[k] * Rise * Burst * Breath * (1 - Shrink[k] * FMath::Sqrt(K));
			B.Head[k]->SetActorLocationAndRotation(B.From, FRotationMatrix::MakeFromX(Dir).ToQuat());
			B.Head[k]->SetActorScale3D(FVector(Neck / 1000, Wide / 100, Wide / 100));
			B.Body[k]->SetActorLocationAndRotation((B.From + Dir * Neck + B.End) / 2, FRotationMatrix::MakeFromZ(Dir).ToQuat());
			B.Body[k]->SetActorScale3D(FVector(Wide / 50, Wide / 50, (Full - Neck) / 100));
			for (int32 n : { k, k + 3 })
			{
				if (!B.Paint[n].IsValid()) { continue; }
				B.Paint[n]->SetScalarParameterValue(TEXT("Power"), Peak[k] * Rise * FMath::Square(1 - K));
				B.Paint[n]->SetVectorParameterValue(TEXT("Axis"), FLinearColor(Dir.X, Dir.Y, Dir.Z, 0));
			}
		}
	}
}

void ASmashPawn::Burn(const FVector& P, const FVector& Dir, bool bFirst)
{
	if (bFirst)
	{
		// 光が出ている間、当たっている所を照らし続ける
		AActor* Lamp = GetWorld()->SpawnActor<AActor>();
		UPointLightComponent* L = NewObject<UPointLightComponent>(Lamp);
		Lamp->SetRootComponent(L);
		L->SetMobility(EComponentMobility::Movable);
		L->bUseInverseSquaredFalloff = false;
		L->LightFalloffExponent = 3;
		L->SetIntensity(14); L->SetAttenuationRadius(4500); L->SetLightColor(FLinearColor(0.35f, 0.75f, 1)); L->SetCastShadows(false);
		L->RegisterComponent();
		Lamp->SetActorLocation(P - Dir * 500);
		Flashes.Add({ Lamp, 0, 14, 2.6f });
		Replay.AddProp(Lamp);
	}
	for (int32 i = 0; i < 6; ++i) { const FVector V = FMath::VRand(); Dust.Add(P + V * 350, V * 800 + FVector(0, 0, 350), 600, 1100, 2.2f, 1, 0.4f, FMath::FRandRange(0.5f, 1.0f)); }
	for (int32 i = 0; i < 16; ++i) { Dust.Spark(P, (FMath::VRand() - Dir * 0.7 + FVector(0, 0, 0.3)) * FMath::FRandRange(1800.f, 6000.f), 1.1f); }
}

void ASmashPawn::UpdateMissiles(float Dt)
{
	UpdateClusters(Dt);
	UpdateOrbits(Dt);
	for (int32 i = Missiles.Num() - 1; i >= 0; --i)
	{
		FMissile& M = Missiles[i];
		if (M.bBomb) { M.Vel.Z -= BombFall * Dt; }
		const FVector Next = M.Pos + M.Vel * Dt;
		const FVector Dir = M.Vel.GetSafeNormal();
		float T = 2;
		ATower* Struck = nullptr;
		bool bHit = Trace(M.Pos, Next, T, false, &Struck);
		if (!bHit) { const double Tg = HitGround(M.Pos, Next); if (Tg <= 1) { bHit = true; T = Tg; } }
		M.Life += Dt;
		if (bHit)
		{
			const FVector P = FMath::Lerp(M.Pos, Next, (double)T);
			// 入口に穴を開け、奥まで食い込んだ所で大きく爆発させる。奥の柱が先になくなるので、撃った向きへ倒れやすい
			FVector Deep = P + Dir * (M.bBomb ? 700.0 : Struck && Struck->StandingRatio() > 0.5f ? FMath::Max(150.0, Struck->Depth(Dir, P.Z) * Tuning.Pierce) : 150.0);
			Deep.Z = FMath::Max(Deep.Z, City::Surface(Deep.Y) + 150); // 地面の下では爆発させない
			// 本格的に崩れているビルが多いときは、次のビルを軽い崩れ方にする
			if (Struck && !Struck->IsBusy() && Struck->Crowded()) { Struck->GoLight(); }
			// 子爆弾は同じビルに何発も重なり、細かい計算だと破片が増えすぎるので、いつも軽い崩れ方にする
			if (M.bBomb) { for (ATower* X : Towers) { if (!X->IsBusy() && X->InReach(Deep)) { X->GoLight(); } } }
			if (Struck) { Struck->bShot = true; }
			// 立っているビルなら、少し遅れて下の階でも爆発する。上だけでなく全体が崩れる
			if (Struck && M.bMain && !Struck->HasFallen() && Tuning.SecondBlast > 0)
			{
				const FVector Base = Struck->GetActorLocation();
				Seconds.Add({ 0.45f, Struck, FVector(Base.X, Base.Y, Base.Z + FMath::Max(500.0, (P.Z - Base.Z) * 0.4)) + Dir.GetSafeNormal2D() * 250, Dir });
			}
			BlastAt(P, Deep, Dir, M.bBomb ? Tuning.ClusterSize : 1);
			Explode(P, M.bBomb ? 0.45f : 1);
		}
		if (bHit || M.Life > AimReach / Tuning.MissileSpeed)
		{
			Keep.Remove(M.Actor);
			M.Actor->Destroy();
			Missiles.RemoveAt(i);
			continue;
		}
		M.Pos = Next;
		// 噴き出す炎と、跡に残る煙
		const FVector Tail = Next - Dir * 290;
		if (M.bBomb && FVector::Dist(M.Pos, M.Trail) > 1100)
		{
			M.Trail = Next;
			Dust.Add(Next - Dir * 150, FMath::VRand() * 40, 190, 160, 0.8f, 0.9f, 1.25f, 0.1f);
		}
		else if (!M.bBomb && FVector::Dist(Tail, M.Trail) > 330)
		{
			M.Trail = Tail;
			Dust.Add(Tail, -Dir * 900 + FMath::VRand() * 60, 150, 300, 1.3f, 1, 1.25f, 0.07f);
		}
		M.Actor->SetActorLocationAndRotation(Next, Dir.Rotation());
	}
	for (int32 i = Seconds.Num() - 1; i >= 0; --i)
	{
		FSecond& B = Seconds[i];
		B.Wait -= Dt;
		if (B.Wait > 0) { continue; }
		if (B.Target.IsValid() && B.Length > 0)
		{
			ATower* X = B.Target.Get();
			if (!X->IsBusy() && X->Crowded()) { X->GoLight(); }
			X->bShot = true;
			X->Thaw(FBox(TArray<FVector>{ B.Pos, B.Pos + B.Dir * B.Length }).ExpandBy(Tuning.BlastRadius));
			X->Blast(B.Pos, B.Dir, 1, B.Size, B.Length);
			Street.Kick(B.Pos, Tuning.BlastRadius * 1.3, 2300);
			Burn(B.Pos, B.Dir, B.bFirst); Burn(B.Pos + B.Dir * B.Length, B.Dir * -1, false);
			Sound->Play(ESmash::Boom, Tuning.Volume * Loud(B.Pos) * (B.bFirst ? 0.5f : 0.35f), 4000);
		}
		else if (B.Target.IsValid()) { BlastAt(B.Pos, B.Pos, B.Dir, B.Size > 1 ? B.Size : Tuning.SecondBlast); Explode(B.Pos); }
		Seconds.RemoveAt(i);
	}
	for (int32 i = Flashes.Num() - 1; i >= 0; --i)
	{
		FFlash& F = Flashes[i];
		F.Age += Dt;
		if (!F.Actor.IsValid()) { Flashes.RemoveAt(i); continue; }
		if (F.Age > F.Life) { F.Actor->Destroy(); Flashes.RemoveAt(i); continue; }
		if (UPointLightComponent* L = F.Actor->FindComponentByClass<UPointLightComponent>()) { L->SetIntensity(F.Peak * FMath::Square(1 - F.Age / F.Life)); }
	}
}

void ASmashPawn::BlastAt(const FVector& Entry, const FVector& Deep, const FVector& Dir, float Size)
{
	Street.Kick(Entry, Tuning.BlastRadius * 1.6, 2600);
	Street.Kick(Deep, Tuning.BlastRadius * 1.6 * Size, 2600);
	for (ATower* X : Towers) { X->Thaw(FBox::BuildAABB(Deep, FVector(Tuning.BlastRadius * 2))); }
	for (ATower* X : Towers)
	{
		if (!Deep.Equals(Entry, 160)) { X->Blast(Entry + Dir * 50, Dir, 1, 0.5f); }
		X->Blast(Deep, Dir, 1, Size);
	}
}

/** 部材が外れた所から土煙を出す。地面に近いほど、街路へ向かって横へ広がる */
void ASmashPawn::UpdateDust(float Dt)
{
	for (ATower* X : Towers)
	{
		for (const FVector& P : X->SteamAt)
		{
			const FVector Out = (P - X->GetActorLocation()).GetSafeNormal2D();
			if (FMath::FRand() < 0.45f) { Dust.Add(P + Out * 200, Out * 200 + FVector(0, 0, FMath::FRandRange(500.f, 1100.f)), 450, FMath::FRandRange(900.f, 1500.f), 3.5f, 0.45f * Tuning.Dust, 1.25f); }
			else { Dust.Spark(P + Out * 100, Out * FMath::FRandRange(200.f, 900.f) + FVector(0, 0, FMath::FRandRange(300.f, 1500.f)), 1.1f); }
		}
		X->SteamAt.Reset();
		const int32 N = X->DustAt.Num();
		if (N == 0) { continue; }
		const FVector Base = X->GetActorLocation();
		const int32 Num = Tuning.Dust > 0 ? FMath::Min(7, FMath::FloorToInt32(N * 0.17f + FMath::FRand())) : 0;
		for (int32 k = 0; k < Num; ++k)
		{
			const FVector P = X->DustAt[FMath::RandHelper(N)];
			if (P.Z < -5000) { continue; }
			const double Low = FMath::Clamp(1 - (P.Z - Base.Z) / 2500, 0.0, 1.0);
			const FVector Out = ((P - Base).GetSafeNormal2D() + FMath::VRand().GetSafeNormal2D() * 0.6).GetSafeNormal2D();
			Dust.Add(P + Out * 150, Out * FMath::FRandRange(250.f, 600.f) * (1 + Low * 2.2) + FVector(0, 0, FMath::FRandRange(20.f, 160.f)), 700, FMath::FRandRange(1300.f, 2400.f) * (1 + Low * 0.5), 6.5f + 3 * Low, 0.8f * Tuning.Dust);
		}
		// 地面の近くで砕けた瓦礫が、そばの車や木をはね飛ばす
		for (int32 k = 0; k < N; k += 4)
		{
			const FVector& P = X->DustAt[k];
			if (P.Z > -5000 && P.Z < City::Ground(P.Y) + 1000) { Street.Kick(P, 650, 1300); }
		}
		X->DustAt.Reset();
	}
	Street.Tick(Dt);
	Dust.Tick(Dt, GetActorLocation(), GetActorRotation());
}

/** 近いほど大きく聞こえる（0.2〜1） */
float ASmashPawn::Loud(const FVector& P) const
{
	return FMath::Clamp(FMath::Pow(9000.f / (float)FMath::Max(1.0, FVector::Dist(P, GetActorLocation())), 0.65f), 0.25f, 1.f);
}

int32 ASmashPawn::NumBusy() const
{
	int32 N = 0;
	for (ATower* X : Towers) { N += X->IsBusy(); }
	return N;
}

/** 倒れてきた塊が隣のビルを押し、耐えきれなくなったら次が倒れる */
void ASmashPawn::UpdateChain(float Dt, float Real)
{
	BannerLeft -= Real;
	if (Banner && !BannerText.IsEmpty()) { Banner->SetText(FText::FromString(BannerText)); BannerText.Reset(); }
	if (Banner) { Banner->SetVisibility(BannerLeft > 0 ? EVisibility::HitTestInvisible : EVisibility::Collapsed); }
	for (ATower* Mark : Stars)
	{
		// 目玉の建物が起こす爆発・地響き・水しぶき
		for (const FVector& P : TArray<FVector>(MoveTemp(Mark->Bombs))) { BlastAt(P, P, FVector(0, 0, 1), 1.9f); Explode(P); Explode(P + FVector(0, 0, 500)); }
		for (const FVector& P : Mark->Thuds) { Sound->Play(ESmash::Thud, Tuning.Volume * Loud(P)); Street.Kick(P, 1500, 1500); for (int32 i = 0; i < 9; ++i) { const FVector V = FMath::VRand().GetSafeNormal2D(); Dust.Add(P + V * 500, V * FMath::FRandRange(500.f, 1300.f) + FVector(0, 0, 120), 700, 1900, 5, 0.8f * Tuning.Dust); } }
		for (const FVector& P : Mark->Splashes) { Sound->Play(ESmash::Thud, Tuning.Volume * Loud(P)); for (int32 i = 0; i < 26; ++i) { const FVector V = FMath::VRand().GetSafeNormal2D(); Dust.Add(P + V * FMath::FRandRange(200.f, 900.f), V * FMath::FRandRange(200.f, 900.f) + FVector(0, 0, FMath::FRandRange(900.f, 3400.f)), 450, 1100, 2.6f, 0.95f, 1.6f); } }
		Mark->Bombs.Reset(); Mark->Thuds.Reset(); Mark->Splashes.Reset();
	}
	for (ATower* X : Towers)
	{
		if (X->Topples == X->SeenTopples) { continue; }
		if (X->Kind().IsMark() && X->SeenTopples == 0) { X->bShot = true; Announce(X->Kind().Words); UE_LOGF(LogTemp, Display, "SMASH star %ls", X->Kind().Name); }
		if (X->SeenTopples == 0 && !X->bShot)
		{
			// ミサイルを当てていないのに倒れた＝巻き込まれた
			++Chain;
			BannerLeft = 4;
			if (Banner) { Banner->SetText(FText::FromString(FString::Printf(TEXT("%d 棟 巻き込み！"), Chain))); }
			UE_LOGF(LogTemp, Display, "SMASH chain %d", Chain);
		}
		X->SeenTopples = X->Topples;
		Sound->Play(ESmash::Thud, Tuning.Volume * 0.7f * Loud(X->GetActorLocation()));
		// 倒れるビルに載っている、またはもたれている破片が宙に残らないようにする
		const FBox Area = FBox::BuildAABB(X->GetActorLocation() + FVector(0, 0, X->Height() / 2), FVector(1700, 1700, X->Height() / 2 + 1000));
		for (ATower* Y : Towers) { Y->Thaw(Area); }
	}
	ChainTimer += Dt;
	if (ChainTimer < 0.08f || Tuning.ChainResist <= 0) { return; }
	// 押せるのは近くのビルだけなので、遠い組は調べない。目玉の建物は遠くまで転がるので、いつも調べる
	TArray<ATower*> Fallen;
	for (ATower* X : Towers) { if (X->HasFallen()) { Fallen.Add(X); } }
	for (ATower* Y : Towers)
	{
		if (Y->HasFallen()) { continue; }
		int32 Near = 0;
		for (const ATower* X : Fallen) { Near += FVector::DistSquared2D(X->GetActorLocation(), Y->GetActorLocation()) < FMath::Square(18000.0); }
		Y->Relax(Near * ChainTimer);
	}
	for (ATower* X : Fallen)
	{
		for (ATower* Y : Towers)
		{
			if (X != Y && (X->Kind().IsMark() || FVector::DistSquared2D(X->GetActorLocation(), Y->GetActorLocation()) < FMath::Square(18000.0)) && X->PressOn(*Y, ChainTimer)) { Shake = FMath::Min(1.5f, Shake + 0.5f); Sound->Play(ESmash::Thud, Tuning.Volume * 0.8f * Loud(Y->GetActorLocation())); }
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
			UE_LOGF(LogTemp, Display, "SMASH clock shot=%.1f game=%.2f replay=%.2f", AutoShots[i], Replay.Now(), Replay.At());
			UE_LOGF(LogTemp, Display, "SMASH heli pos=(%.0f,%.0f,%.0f) aim=(%.1f,%.1f) slow=%.2f ring=%.2f speed=%.2f zoom=%.2f push=%.0f out=%.2f go=%.0f lift=%.0f", HeliPos.X, HeliPos.Y, HeliPos.Z, Aim.Pitch, Aim.Yaw, Slow, RingAngle, RingSpeed, RingZoom, RingPush, RingOut, RingGo, RingLift);
			if (bTank) { UE_LOGF(LogTemp, Display, "SMASH tank shot=%.1f pos=(%.0f,%.0f,%.0f) yaw=%.1f speed=%.0f turn=%.1f drag=%.2f gun=(%.1f,%.1f)", AutoShots[i], Drive.Pos.X, Drive.Pos.Y, Drive.Pos.Z, Drive.Yaw, Drive.Speed, Drive.Turn, Drive.Drag, HeliRot.Pitch, HeliRot.Yaw); }
			int32 St = 0, Fr = 0, Ac = 0, To = 0, Touched = 0, Fz = 0;
			for (ATower* X : Towers) { X->AddStatus(St, Fr, Ac, To); Touched += X->IsTouched(); Fz += X->NumFrozen(); }
			UE_LOGF(LogTemp, Display, "SMASH t=%.1f touched=%d chain=%d standing=%d/%d released=%d active=%d frozen=%d frame avg=%.1fms max=%.1fms game=%.1f render=%.1f gpu=%.1f", AutoTime, Touched, Chain, St, To, Fr, Ac, Fz, FrameSum / FMath::Max(1, FrameCount) * 1000, FrameMax * 1000, CostGame / FMath::Max(1, FrameCount), CostRender / FMath::Max(1, FrameCount), CostGpu / FMath::Max(1, FrameCount));
			for (ATower* X : Towers) { if (X->HasFallen()) { UE_LOGF(LogTemp, Display, "SMASH fallen %ls", *X->Top()); } }
			for (ATower* X : Towers) { if (X->LostMass() > 0) { UE_LOGF(LogTemp, Display, "SMASH weight at=(%.0f,%.0f) floors=%.0f lost=%.0ft full=%.0ft", X->GetActorLocation().X, X->GetActorLocation().Y, X->Height() / 350, X->LostMass() / 1000, X->FullMass() / 1000); } }
			FrameMax = FrameSum = 0; FrameCount = 0; CostGame = CostRender = CostGpu = 0;
		}
	}
	// 1秒ごとの重さ（一番重い瞬間を見るため）
	SecSum += Dt; SecMax = FMath::Max(SecMax, Dt); ++SecCount; SecGame += FPlatformTime::ToMilliseconds(GGameThreadTime);
	if (SecSum >= 1)
	{
		Board.Log(AutoTime);
		int32 Light = 0, Moving = 0;
		for (ATower* X : Towers) { if (X->NumMoving() > 100) { UE_LOGF(LogTemp, Display, "SMASH heavy at=(%.0f,%.0f) floors=%.0f moving=%d frozen=%d busy=%d", X->GetActorLocation().X, X->GetActorLocation().Y, X->Height() / 350, X->NumMoving(), X->NumFrozen(), X->IsBusy()); } }
		for (ATower* X : Towers) { Light += X->IsLight(); Moving += X->NumMoving(); }
		UE_LOGF(LogTemp, Display, "SMASH sec %.0f avg=%.1f max=%.0f game=%.1f busy=%d light=%d moving=%d cars=%d slow=%.1f turn=%.1f move=%.0f gpu=%.1f dust=%d", AutoTime, SecSum / SecCount * 1000, SecMax * 1000, SecGame / SecCount, NumBusy(), Light, Moving, Street.Kicked, Slow, SecTurn, SecMove, FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()), Dust.Num());
		UE_LOGF(LogTemp, Display, "SMASH cost %.0f tower=%.1f light=%.1f chain=%.1f dust=%.1f tape=%.2f", AutoTime, ATower::CostTick / SecCount * 1000, ATower::CostLight / SecCount * 1000, CostPawn / SecCount * 1000, CostDust / SecCount * 1000, CostTape / SecCount * 1000);
		ATower::CostTick = ATower::CostLight = CostPawn = CostDust = CostTape = 0;
		SecTurn = SecMove = 0;
		SecSum = SecMax = 0; SecCount = 0; SecGame = 0;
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

AActor* ASmashPawn::SpawnMesh(UStaticMesh* Mesh)
{
	AStaticMeshActor* A = GetWorld()->SpawnActor<AStaticMeshActor>();
	UStaticMeshComponent* C = A->GetStaticMeshComponent();
	C->SetMobility(EComponentMobility::Movable);
	C->SetStaticMesh(Mesh);
	C->SetCollisionProfileName(TEXT("NoCollision"));
	return A;
}

/** ヘリとミサイルの形を作る。前が+X。 */
void ASmashPawn::MakeHeli()
{
	const FLinearColor Yellow(0.95f, 0.42f, 0.03f, 0.75f), White(0.85f, 0.84f, 0.80f, 0.7f), Dark(0.035f, 0.04f, 0.05f, 0.45f), Glass(0.02f, 0.06f, 0.09f, 1), Metal(0.30f, 0.31f, 0.33f, 0.6f), Red(0.75f, 0.05f, 0.03f, 0.7f);
	FShape B;
	// 胴体から尾まで
	B.Body({ { 345, -30, 3, 3 }, { 335, -29, 42, 36 }, { 295, -22, 82, 74 }, { 225, -8, 114, 110 }, { 130, 6, 132, 136 }, { 20, 12, 136, 145 }, { -90, 14, 131, 138 }, { -185, 26, 106, 110 }, { -265, 44, 70, 70 }, { -350, 58, 42, 43 }, { -600, 80, 29, 30 }, { -800, 98, 20, 22 }, { -815, 99, 4, 4 } },
		[&](const FVector& P, const FVector& N)
		{
			const bool bFront = P.X > 88 && P.Z > -52 + FMath::Max(0.0, 230 - P.X) * 0.28 && FMath::Abs(P.Y) > 7 && !(P.X > 168 && P.X < 184 && P.Z > 0);
			const bool bRear = P.X < 62 && P.X > -92 && P.Z > 22 && P.Z < 108 && FMath::Abs(N.Y) > 0.5;
			if (bFront || bRear) { return Glass; }
			if (P.Z < -98) { return Dark; }
			if (P.X < 330 && P.X > -700 && P.Z > -84 + (100 - P.X) * 0.13 && P.Z < -62 + (100 - P.X) * 0.13) { return White; }
			return Yellow;
		}, 48, 6, 2.3);
	// 屋根のエンジン、排気口、軸
	B.Body({ { 95, 140, 5, 5 }, { 80, 146, 48, 28 }, { 20, 152, 66, 44 }, { -110, 150, 66, 46 }, { -220, 128, 44, 34 }, { -290, 104, 10, 10 } },
		[&](const FVector& P, const FVector&) { return P.X > 74 ? Dark : Yellow; }, 20, 4, 3);
	for (int32 Side : { -1, 1 })
	{
		B.Tube(FVector(-150, Side * 46, 168), FVector(-225, Side * 72, 182), 19, Metal, 23);
		B.Tube(FVector(-222, Side * 71, 181.5), FVector(-226, Side * 72.4, 182.2), 18, Dark);
		// 脚
		B.Tube(FVector(-215, Side * 128, -222), FVector(215, Side * 128, -222), 9, Metal);
		B.Tube(FVector(215, Side * 128, -222), FVector(275, Side * 128, -186), 9, Metal, 6);
		for (double X : { 120.0, -110.0 }) { B.Tube(FVector(X, Side * 70, -105), FVector(X, Side * 128, -222), 8, Metal); }
		// 横の翼とロケットの筒
		B.Wing(FVector(5, Side * 110, -36), FVector(-5, Side * 200, -48), FVector::ForwardVector, 120, 90, 14, Yellow);
		B.Body({ { 128, -58, 30, 30, Side * 200.0 }, { 126, -58, 38, 38, Side * 200.0 }, { -110, -58, 38, 38, Side * 200.0 }, { -150, -58, 16, 16, Side * 200.0 } },
			[&](const FVector& P, const FVector& N) { return N.X > 0.9 ? Dark : P.X > 95 ? Red : White; }, 20, 3);
		// 尾翼
		B.Wing(FVector(-640, Side * 20, 86), FVector(-665, Side * 150, 88), FVector::ForwardVector, 85, 55, 9, Yellow);
		B.Wing(FVector(-664, Side * 150, 50), FVector(-684, Side * 150, 135), FVector::ForwardVector, 62, 44, 8, White);
	}
	B.Wing(FVector(-765, 0, 85), FVector(-860, 0, 275), FVector::ForwardVector, 125, 70, 14, Yellow);
	B.Wing(FVector(-847, 0, 249), FVector(-861, 0, 277), FVector::ForwardVector, 77, 69, 16, White);
	B.Wing(FVector(-745, 0, 80), FVector(-790, 0, -20), FVector::ForwardVector, 90, 45, 11, Yellow);
	B.Tube(FVector(-10, 0, 180), FVector(-10, 0, 232), 15, Metal, 12);

	FShape R;
	R.Tube(FVector(0, 0, -14), FVector(0, 0, 16), 34, Metal, 20);
	for (int32 k = 0; k < 4; ++k)
	{
		const FVector D = FRotator(0, k * 90, 0).Vector(), C(-D.Y, D.X, 0.06);
		R.Wing(D * 20, D * 520, C, 40, 40, 7, Dark);
		R.Wing(D * 520, D * 610, C, 40, 34, 7, White);
	}
	FShape T;
	T.Tube(FVector(0, -10, 0), FVector(0, 14, 0), 13, Metal);
	for (int32 k = 0; k < 4; ++k)
	{
		const double A = k * PI / 2;
		const FVector D(FMath::Cos(A), 0, FMath::Sin(A)), C(-D.Z, 0.15, D.X);
		T.Wing(D * 8, D * 92, C, 19, 19, 4, Dark);
		T.Wing(D * 92, D * 112, C, 19, 17, 4, Red);
	}
	// ミサイル
	FShape M;
	M.Body({ { 330, 0, 2, 2 }, { 315, 0, 11, 11 }, { 270, 0, 27, 27 }, { 205, 0, 40, 40 }, { 140, 0, 44, 44 }, { -230, 0, 44, 44 }, { -262, 0, 34, 34 }, { -268, 0, 24, 24 } },
		[&](const FVector& P, const FVector& N) { return N.X < -0.9 ? Dark : P.X > 175 ? Red : P.X > 60 && P.X < 95 ? Yellow : P.X < -200 ? Metal : White; }, 20, 4);
	for (int32 k = 0; k < 4; ++k)
	{
		const double A = PI / 4 + k * PI / 2;
		const FVector D(0, FMath::Cos(A), FMath::Sin(A));
		M.Wing(FVector(-185, 0, 0) + D * 38, FVector(-222, 0, 0) + D * 118, FVector::ForwardVector, 130, 62, 9, Red);
		M.Wing(FVector(95, 0, 0) + D * 40, FVector(80, 0, 0) + D * 74, FVector::ForwardVector, 60, 28, 7, Red);
	}
	MissileMesh = M.Make(this);
	// レーザーの根もと。長さ1000・太さ100で作り、使うときに伸ばす
	FShape H;
	H.Body({ { 0, 0, 14, 14 }, { 150, 0, 24, 24 }, { 500, 0, 64, 64 }, { 800, 0, 93, 93 }, { 1000, 0, 100, 100 } }, [](const FVector&, const FVector&) { return FLinearColor::White; }, 32, 5);
	BeamHead = H.Make(this, TEXT("/Game/M_Beam.M_Beam"));
	BeamPaint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/M_Beam.M_Beam"));
	PillarPaint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/M_Pillar.M_Pillar"));

	Heli = GetWorld()->SpawnActor<AActor>();
	auto Part = [&](USceneComponent* To, UStaticMesh* Mesh, const FVector& P)
	{
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(Heli);
		if (To) { C->SetupAttachment(To); } else { Heli->SetRootComponent(C); }
		C->SetMobility(EComponentMobility::Movable);
		C->SetStaticMesh(Mesh);
		C->SetCollisionProfileName(TEXT("NoCollision"));
		C->SetRelativeLocation(P);
		C->RegisterComponent();
		return C;
	};
	USceneComponent* Root = Part(nullptr, B.Make(this), FVector::ZeroVector);
	Rotor = Part(Root, R.Make(this), FVector(-10, 0, 238));
	TailRotor = Part(Root, T.Make(this), FVector(-815, 32, 170));

	StartRing();
}

void ASmashPawn::SetMode(EMode NewMode)
{
	const bool bBack = NewMode == EMode::Mouse && Mode != EMode::Mouse;
	Mode = NewMode;
	MouseWait = 0.4f;
	bPressed = false; Halt();
	HeliVel = FVector::ZeroVector;
	if (bBack) { RingAngle = HeliPos.Rotation().Yaw; RingOut = RingLift = RingPush = 0; LookOff = FRotator::ZeroRotator; } // 街の周りへ戻る
	if (Mode == EMode::Orbit) { TYaw = Yaw = HeliPos.Rotation().Yaw; } // ヘリのいる方角から眺め始める
	if (Hint) { Hint->SetText(FText::FromString(
		bTank ? TEXT("↑ ↓：走る・下がる　← →：曲がる　逆のキーか右クリック：止まる　左クリック：撃つ　スクロール：低く・高く　左ドラッグ：見回す　R：やり直す　Esc：終了") :
		Mode == EMode::Mouse ? TEXT("← →：回る　　↑ ↓：進む・戻る　　逆のキーか右クリック：止まる　　左クリック：撃つ　　スクロール：低く・高く　　左ドラッグ：見回す　　R：同じ街でやり直す　　V：操作を切り替える　　Esc：終了") :
		Mode == EMode::Orbit ? TEXT("【眺める】クリック：ミサイル　　ドラッグ：回る　　スクロール：寄る・引く　　スペース：スロー　　R：同じ街でやり直す　　V：操作を切り替える　　Esc：終了") :
		TEXT("【キーボード】マウス：狙う　　クリック：ミサイル　　W A S D：移動　　E / Q：上昇 / 下降　　スペース：スロー　　R：同じ街でやり直す　　V：操作を切り替える　　Esc：終了"))); }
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

void ASmashPawn::Explode(const FVector& P, float Rich)
{
	// まわりの壁を照らす光
	AActor* Lamp = GetWorld()->SpawnActor<AActor>();
	UPointLightComponent* L = NewObject<UPointLightComponent>(Lamp);
	Lamp->SetRootComponent(L);
	L->SetMobility(EComponentMobility::Movable);
	L->bUseInverseSquaredFalloff = false;
	L->LightFalloffExponent = 3;
	L->SetIntensity(20); L->SetAttenuationRadius(4500); L->SetLightColor(FLinearColor(1, 0.5f, 0.18f)); L->SetCastShadows(false);
	L->RegisterComponent();
	Lamp->SetActorLocation(P + (GetActorLocation() - P).GetSafeNormal() * 700);
	Flashes.Add({ Lamp, 0, 20 });
	Replay.AddProp(Lamp);
	const float Big = Tuning.BlastRadius / 1000;
	for (int32 i = 0; i < 14 * Rich; ++i) // 炎の玉。冷えると黒っぽい煙になる
	{
		const FVector V = FMath::VRand();
		Dust.Add(P + V * 250 * Big, V * FMath::FRandRange(500.f, 1700.f) * Big + FVector(0, 0, 350), 700 * Big, FMath::FRandRange(900.f, 1600.f) * Big, 2.6f, 1, 0.33f, FMath::FRandRange(0.5f, 1.0f));
	}
	for (int32 i = 0; i < 26 * Rich; ++i) { Dust.Spark(P, (FMath::VRand() + FVector(0, 0, 0.35)) * FMath::FRandRange(1800.f, 5200.f), 0.9f); }
	for (int32 i = 0; i < 8 * Rich && Tuning.Dust > 0; ++i)
	{
		const FVector V = FMath::VRand();
		Dust.Add(P + V * 300, V * FMath::FRandRange(700.f, 1900.f) + FVector(0, 0, 250), 600, FMath::FRandRange(900.f, 1700.f), 4.5f, 0.85f * Tuning.Dust, 0.6f); // 爆発の煙は少し暗い
	}
	const float Near = Loud(P);
	Shake = FMath::Min(1.5f, Shake + Near);
	Sound->Play(ESmash::Boom, Tuning.Volume * Near, FMath::Lerp(1500.f, 16000.f, Near * Near)); // 遠いほどこもった音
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
	SecTurn += FMath::RadiansToDegrees(R.Quaternion().AngularDistance(LastCamRot.Quaternion())); SecMove += FVector::Dist(P, LastCamPos);
	LastCamRot = R; LastCamPos = P;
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
	Out = From + Dir * AimReach;
	if (Trace(From, Out, T, false, Which)) { Out = FMath::Lerp(From, Out, (double)T); return true; }
	const double Tg = HitGround(From, Out);
	if (Tg <= 1) { Out = FMath::Lerp(From, Out, Tg); }
	return false;
}

void ASmashPawn::FireAt(const FVector& Target, const FVector& Look)
{
	AimAt = Target;
	if (bTank) { FireTank(Target); return; }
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

FVector2D ASmashPawn::AimByMouse(APlayerController* PC)
{
	FVector2D Mouse = LastMouse;
	Cursor(PC, Mouse);
	FVector From = GetActorLocation(), Dir = Aim.Vector(), Target;

	// 左：動かさずに離せばその場所へミサイル、動かせば見回す
	if (PC->WasInputKeyJustPressed(EKeys::LeftMouseButton) && !bUiClick) { bPressed = true; Dragged = 0; LastMouse = PressMouse = Mouse; }
	if (bPressed && PC->IsInputKeyDown(EKeys::LeftMouseButton))
	{
		const FVector2D D = Mouse - LastMouse;
		Dragged += D.Size();
		if (Dragged > 8)
		{
			LookOff.Yaw = FMath::Clamp(LookOff.Yaw + D.X * 0.2f, -80.0, 80.0);
			LookOff.Pitch = FMath::Clamp(LookOff.Pitch - D.Y * 0.16f, -50.0, 50.0);
		}
	}
	if (bPressed && PC->WasInputKeyJustReleased(EKeys::LeftMouseButton))
	{
		bPressed = false;
		if (Dragged <= 8 && PC->DeprojectScreenPositionToWorld(PressMouse.X, PressMouse.Y, From, Dir))
		{
			ATower* Which = nullptr;
			if (bTank) { From += Dir * FVector::Dist(From, HeliPos) * 0.9; } // 透けている壁は狙わない
			if (Pick(From, Dir, Target, &Which)) { Tower = Which; }
			FireAt(Target, Dir);
		}
	}
	LastMouse = Mouse;
	if (PC->WasInputKeyJustPressed(EKeys::MouseScrollUp)) { TRingZoom -= 0.1f; }
	if (PC->WasInputKeyJustPressed(EKeys::MouseScrollDown)) { TRingZoom += 0.1f; }
	TRingZoom = FMath::Clamp(TRingZoom, 0.f, 1.f);
	return Mouse;
}

FVector2D ASmashPawn::LeanByMouse(APlayerController* PC, const FVector2D& Mouse)
{
	if (PC->WasInputKeyJustPressed(EKeys::RightMouseButton)) { bStick = true; StickFrom = Mouse; }
	if (!PC->IsInputKeyDown(EKeys::RightMouseButton)) { bStick = false; }
	int32 W = 0, H = 0; PC->GetViewportSize(W, H);
	auto Lean = [&](double Off) { Off /= FMath::Max(1, W); return bStick ? FMath::Sign(Off) * FMath::Clamp((FMath::Abs(Off) - 0.01) / 0.14, 0.0, 1.0) : 0; };
	return FVector2D(Lean(Mouse.X - StickFrom.X), Lean(StickFrom.Y - Mouse.Y));
}

FVector2D ASmashPawn::SteerByMouse(APlayerController* PC, float Real)
{
	const FVector2D Mouse = AimByMouse(PC);
	// 左右で回り、上下で進む・戻る。離した後もしばらく動き続け、逆を1回押すと止まる
	auto Down = [&](const FKey& A, const FKey& B) { return PC->IsInputKeyDown(A) || PC->IsInputKeyDown(B); };
	auto Hit = [&](const FKey& A, const FKey& B) { return PC->WasInputKeyJustPressed(A) || PC->WasInputKeyJustPressed(B); };
	FVector2D Push;
	Push.X = Round.Step(Down(EKeys::Right, EKeys::D), Down(EKeys::Left, EKeys::A), Hit(EKeys::Right, EKeys::D), Hit(EKeys::Left, EKeys::A), true, Real, Tuning.Glide);
	Push.Y = Forth.Step(Down(EKeys::Up, EKeys::W), Down(EKeys::Down, EKeys::S), Hit(EKeys::Up, EKeys::W), Hit(EKeys::Down, EKeys::S), FMath::Abs(RingGo) > Tuning.AheadSpeed * 0.25, Real, Tuning.Glide);
	// 右ボタンを押したまま動かすと、押した所から離れるほど速く動く。動かさなければ止まる
	const FVector2D Lean = LeanByMouse(PC, Mouse);
	if (bStick)
	{
		if (!Down(EKeys::Right, EKeys::D) && !Down(EKeys::Left, EKeys::A)) { Round.Set(Push.X = Lean.X); }
		if (!Down(EKeys::Up, EKeys::W) && !Down(EKeys::Down, EKeys::S)) { Forth.Set(Push.Y = Lean.Y); }
	}
	return Push;
}

float FGlide::Step(bool bPlus, bool bMinus, bool bHitPlus, bool bHitMinus, bool bMoving, float Dt, float Keep)
{
	constexpr float Turn = 1; // 止めるキーをこの秒数より長く押し続けたら、そのまま逆へ動く。この秒数のうちに押し直したら、初めから一番速く折り返す
	if (bHitPlus) { Last = 1; }
	if (bHitMinus) { Last = -1; }
	const float Side = bPlus && bMinus ? Last : bPlus ? 1 : bMinus ? -1 : 0; // 両方押していたら、後から押したほう
	Since += Dt;
	if (Side * Power < 0 && bMoving && (Side > 0 ? bHitPlus : bHitMinus)) { Set(0); Brake = Side; Since = 0; }
	if (Brake != 0)
	{
		if (Side == Brake && Since < Turn && !(Since > 0 && (Side > 0 ? bHitPlus : bHitMinus))) { return 0; }
		Brake = 0;
	}
	if (Side != 0)
	{
		if (Side * Power < 0) { Power = Since = 0; } // 端で止まっているときなど。すぐ折り返す
		if (Power == 0) { Held = Since < Turn ? 1.2f : 0; Since = 9; }
		Held += Dt; Coast = 0;
		return Power = Side * FMath::Lerp(0.5f, 1.f, FMath::SmoothStep(0.f, 1.2f, Held));
	}
	Coast += Dt;
	const float Fade = FMath::Min(Keep, 1.5f); // 最後の1.5秒で、ゆっくり止まる
	if (Coast >= Keep + Fade) { Power = 0; }
	return Power * (1 - FMath::SmoothStep(Keep, Keep + FMath::Max(0.01f, Fade), Coast));
}

/** 街を囲む角の丸い四角の大きさ。ビルのすぐ外側を通る */
static double RingSize(double Angle)
{
	const double C = FMath::Cos(FMath::DegreesToRadians(Angle)), S = FMath::Sin(FMath::DegreesToRadians(Angle));
	return FMath::Pow(FMath::Pow(C / 50000, 4) + FMath::Pow(S / 36000, 4), -0.25);
}

static double RingBase(double Zoom) { return FMath::Lerp(1.0, 1.4, Zoom); }

/** ヘリのいる所。Zoom は 0=近くて低い、1=遠くて高い。Out は前後のキーで動いた分（四角の大きさの何倍か。負なら街の中へ） */
static FVector RingAt(double Angle, double Zoom, double Out)
{
	const double C = FMath::Cos(FMath::DegreesToRadians(Angle)), S = FMath::Sin(FMath::DegreesToRadians(Angle));
	const double R = RingSize(Angle) * (RingBase(Zoom) + Out);
	return FVector(C * R, S * R, FMath::Lerp(4500.0, 30000.0, Zoom) + (City::Rows - 1) * City::Step * (0.5 + 0.5 * S)); // 坂の上の側では、その分だけ高く
}

/** 街の真ん中を見る向き */
static FRotator RingLook(const FVector& P) { return (FVector(0, 0, 4500) - P).Rotation(); }

/** ヘリと戦車を乗り換える。ヘリは元いた所、戦車は前に止めた所から */
void ASmashPawn::SetRide(bool bInTank)
{
	bTank = Board.bTank = bInTank;
	LookOff = FRotator::ZeroRotator; CamPull = 1; CamLift = 0;
	if (bTank)
	{
		if (!Drive.bPlaced) { PlaceTank(); }
		Drive.CamYaw = Drive.Yaw; Drive.Speed = Drive.Turn = 0; Drive.CamZ = -1e6;
		HeliRot = FRotator(0, Drive.Yaw, 0);
	}
	else { HeliPos = RingAt(RingAngle, RingZoom, RingOut) + FVector(0, 0, RingLift); Aim = HeliRot = RingLook(HeliPos); }
	ShowRide(bTank);
	SeeThrough(bTank);
	SetMode(EMode::Mouse); // 操作の説明を出し直す
	UE_LOGF(LogTemp, Display, "SMASH ride tank=%d t=%.2f", bTank, AutoTime);
}

void ASmashPawn::StartRing()
{
	RingZoom = TRingZoom = 0.5f; Halt(); RingOut = RingLift = RingPush = 0; LookOff = FRotator::ZeroRotator; RingAngle = 60;
	if (Star)
	{
		// 目玉の建物の手前（FLayout が低くしてある側）に立ち、画面の真ん中より少し左に入れる。日の当たる側でもある
		const FVector S = Star->GetActorLocation(), Open = FVector(9800, 19200, 0).GetSafeNormal();
		double Best = -1;
		for (double A = 0; A < 180; A += 0.5)
		{
			const double Fit = (RingAt(A, RingZoom, 0) - S).GetSafeNormal2D() | Open;
			if (Fit > Best) { Best = Fit; RingAngle = A; }
		}
		const FVector P = RingAt(RingAngle, RingZoom, 0);
		LookOff.Yaw = FRotator::NormalizeAxis((S - P).Rotation().Yaw + 11 - RingLook(P).Yaw);
	}
	HeliPos = RingAt(RingAngle, RingZoom, 0);
	HeliVel = FVector::ZeroVector;
	Aim = HeliRot = RingLook(HeliPos) + LookOff;
}

/** そこを飛べる一番低い高さ。街の中では屋根の上、海の側で遠くへ下がったら橋の上 */
double ASmashPawn::RingFloor(const FVector& P) const
{
	double Z = FMath::Lerp(P.Z, 13500.0, FMath::SmoothStep(8000.0, 12500.0, City::Quay - P.Y));
	for (ATower* X : Towers)
	{
		const FVector At = X->GetActorLocation();
		const double Near = 1 - FMath::SmoothStep(3000.0, 4500.0, FVector::Dist2D(P, At));
		if (Near <= 0) { continue; }
		const double Top = At.Z + (X->HasFallen() ? FMath::Max(3000.0, X->Height() * X->StandingRatio() + 1500.0) : X->Tip() + 1500.0);
		Z = FMath::Max(Z, FMath::Lerp(P.Z, Top, Near));
	}
	return FMath::Max(Z, P.Z);
}

void ASmashPawn::TickRing(const FVector2D& Push, float Real)
{
	// 画面が一瞬止まっても、その分を一気に進めない
	const float Dt = FMath::Min(Real, 0.05f);
	auto Chase = [&](double& Now, double Want) // 折り返しは素早く
	{
		Now += (Want - Now) * (1 - FMath::Exp((Want * Now < 0 ? -8 : -5) * Dt));
		if (Want == 0 && FMath::Abs(Now) < 0.02) { Now = 0; }
	};
	Chase(RingSpeed, -Push.X * 360 / FMath::Max(10.f, Tuning.LapTime)); // 街を向いて右へ動くと、角度は減る
	const double Behind = RingFloor(RingAt(RingAngle, RingZoom, RingOut)) - HeliPos.Z;
	const double Wait = FMath::Clamp(1 - Behind / 1300, 0.0, 1.0); // 屋根より低い間は、上がりきるのを待ちながら動く
	const double Turn = RingSpeed * Wait * Dt;
	RingAngle = FRotator::NormalizeAxis(RingAngle + Turn);
	if (!bPressed) { LookOff.Yaw *= FMath::Exp(-FMath::Abs(Turn) / 25); } // 見回してずれた向きは、回るにつれて街の正面へ戻る
	RingZoom = FMath::IsNearlyEqual(RingZoom, TRingZoom, 0.0005f) ? TRingZoom : FMath::Lerp(RingZoom, TRingZoom, 1 - FMath::Exp(-5 * Dt));

	// 進む・戻る。街の真ん中の手前と、街全体が見える遠さで、ゆっくり止まる
	constexpr double Inner = 0.3, Outer = 2.0, Soft = 0.12;
	const double Size = RingSize(RingAngle), Base = RingBase(RingZoom);
	const double Room = Push.Y > 0 ? Base + RingOut - Inner : Outer - Base - RingOut;
	Chase(RingGo, Push.Y * Tuning.AheadSpeed * FMath::Clamp(Room / Soft, 0.0, 1.0));
	RingOut = FMath::Clamp(RingOut - RingGo * Wait * Dt / Size, Inner - Base, Outer - Base);

	FVector P = RingAt(RingAngle, RingZoom, RingOut);
	const FVector Out = P.GetSafeNormal2D();
	const double Lift = RingFloor(P) - P.Z;
	RingLift += FMath::Clamp((Lift - RingLift) * (Lift > RingLift ? 3.0 : 0.6), -2500.0, 6000.0) * Dt;
	// 崩れたビルのそばでは画面が瓦礫で埋まるので、外へよける。向きは変えない。街の中では、よけずに上を飛ぶ
	double Need = 0;
	for (ATower* X : Towers)
	{
		const FVector D = P - X->GetActorLocation();
		if (X->HasFallen() && D.Z < X->Height() + 800) { Need = FMath::Max(Need, 6500 - D.Size2D()); }
	}
	Need *= FMath::Clamp((Base + RingOut - 0.9) / 0.1, 0.0, 1.0);
	RingPush = FMath::FInterpConstantTo(RingPush, Need, Dt, Tuning.EscapeSpeed);
	P.Z += RingLift;
	const FVector Next = P + Out * RingPush;
	HeliVel = Dt > 0 ? (Next - HeliPos) / Dt : FVector::ZeroVector;
	float T;
	if (bAuto && HeliVel.Size() > 1 && Trace(HeliPos, Next, T, true)) { UE_LOGF(LogTemp, Display, "SMASH bump t=%.2f", AutoTime); } // ビルに入り込んだら、自動確認で分かるように
	HeliPos = Next;
	// 街の中へ進むほど見下ろすが、真下は向かないように、半分だけ手前から見た向きにする
	FVector Eye = P;
	if (RingOut < 0) { const FVector2D E = FVector2D(P) - FVector2D(Out) * (RingOut * Size * 0.5); Eye.X = E.X; Eye.Y = E.Y; }
	Aim = RingLook(Eye) + LookOff;
	Aim.Pitch = FMath::Clamp(Aim.Pitch, -75.0, 40.0);
}

/** キーボード操縦。好きな所へ飛べる */
void ASmashPawn::FlyFree(const FVector& Want, float HeliDt)
{
	// 崩れたビルのそばにいると画面が瓦礫で埋まるので、外と上へ自動で逃がす
	FVector Escape = FVector::ZeroVector;
	for (ATower* X : Towers)
	{
		const FVector D = HeliPos - X->GetActorLocation();
		if (!X->HasFallen() || D.Size2D() > 4500 || D.Z > X->Height() + 800) { continue; }
		const double Near = 1 - D.Size2D() / 4500;
		Escape += D.GetSafeNormal2D() * Near * 5000;
		if (D.Z < 4500) { Escape.Z += Near * 5000; }
	}
	Escape = Escape.GetClampedToMaxSize(Tuning.EscapeSpeed);
	HeliVel += (Want + Escape - HeliVel) * (1 - FMath::Exp(-2.6f * HeliDt));

	// 立っている建物にはぶつかって跳ね返る。崩れた破片は気にせず飛べる
	const FVector Step = HeliVel * HeliDt;
	float T;
	if (Step.Size() > 0.1 && Trace(HeliPos, HeliPos + Step + Step.GetSafeNormal() * 700, T, true)) { HeliVel *= -0.35f; }
	else { HeliPos += Step; }
	HeliPos.Z = FMath::Clamp(HeliPos.Z, City::Surface(HeliPos.Y) + 350, 32000.0);
	const FVector2D Far = FVector2D(HeliPos).GetClampedToMaxSize(105000);
	HeliPos.X = Far.X; HeliPos.Y = Far.Y;
}

void ASmashPawn::TickHeli(APlayerController* PC, float Real)
{
	// スロー中もヘリはあまり遅くならない。崩れていく周りを飛び回って眺められる
	const float HeliDt = Real * FMath::Lerp(1.f, Slow, 0.5f);
	if (Mode == EMode::Mouse) { TickRing(PC ? SteerByMouse(PC, Real) : FVector2D::ZeroVector, Real); } // 押したとおりに動くように、スロー中も速さを変えない
	else { FlyFree(PC ? SteerByKeys(PC, Real) : FVector::ZeroVector, HeliDt); }
	const FRotator Flat(0, Aim.Yaw, 0);
	const FVector Fwd = Flat.Vector(), Side = FRotationMatrix(Flat).GetScaledAxis(EAxis::Y);

	// 進む向きに機体を傾ける
	const FRotator Tilt(Aim.Pitch * 0.35f - (HeliVel | Fwd) / Tuning.HeliSpeed * 16, Aim.Yaw, (HeliVel | Side) / Tuning.HeliSpeed * 22);
	HeliRot = FMath::RInterpTo(HeliRot, Tilt, HeliDt, 7);
	Heli->SetActorLocationAndRotation(HeliPos, HeliRot);
	Rotor->AddLocalRotation(FRotator(0, FMath::Fmod(1500 * Real * Slow, 360), 0));
	TailRotor->AddLocalRotation(FRotator(FMath::Fmod(1900 * Real * Slow, 360), 0, 0));

	const FVector Look = Aim.Vector(), Up = FRotationMatrix(Aim).GetScaledAxis(EAxis::Z);
	// マウス操作では画面のどこでも撃てるように、ヘリを小さめ・下寄りに映す
	const float Back = Mode == EMode::Keys ? 3600 : 4600;
	const FVector Pivot = HeliPos + Up * (Mode == EMode::Keys ? 900 : 0.22f * Back);
	FVector Cam = Pivot - Look * Back;
	// 後ろにビルがあれば寄る。急に寄ったり離れたりすると酔うので、なめらかに変える
	float T;
	const float Pull = Trace(Pivot, Cam, T, true) ? FMath::Max(0.05f, T - 0.08f) : 1;
	CamPull = FMath::FInterpTo(CamPull, Pull, Real, Pull < CamPull ? 6.f : 1.2f);
	Cam = FMath::Lerp(Pivot, Cam, (double)CamPull);
	Cam.Z = FMath::Max(Cam.Z, City::Surface(Cam.Y) + 80);
	double Lift = 0;
	for (ATower* X : Towers)
	{
		// 瓦礫の山の中にカメラを入れない
		if (X->HasFallen() && FVector::DistSquared2D(Cam, X->GetActorLocation()) < FMath::Square(2300.0)) { Lift = FMath::Max(Lift, X->GetActorLocation().Z + 2200 - Cam.Z); }
	}
	CamLift = FMath::FInterpTo(CamLift, Lift, Real, 1.5);
	Cam.Z += CamLift;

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
		if (!bUiClick && (PC->WasInputKeyJustPressed(EKeys::LeftMouseButton) || PC->WasInputKeyJustPressed(EKeys::RightMouseButton)))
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
	P.Z = FMath::Max(P.Z, City::Surface(P.Y) + 150);
	PlaceCamera(P, (Center - P).Rotation(), Real);
}

void ASmashPawn::WarmUp(float Real)
{
	if (WarmLeft <= 0) { return; }
	const FVector Ahead = HeliRot.Vector();
	if (WarmBeams.IsEmpty())
	{
		// 正面のいちばん遠いビル。小さくしか見えないので、準備中に色が変わっても目立たない
		double Best = 0;
		for (ATower* X : Towers)
		{
			const FVector To = X->GetActorLocation() - HeliPos;
			if ((To.GetSafeNormal2D() | Ahead.GetSafeNormal2D()) > 0.9 && To.Size2D() > Best) { Best = To.Size2D(); WarmTower = X; }
		}
		if (WarmTower.IsValid()) { WarmTower->Warm(true); }
		for (int32 k = 0; k < 3; ++k)
		{
			AActor* A = k == 1 ? SpawnMesh(BeamHead) : SpawnShape(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"), HeliPos, FVector(1), FLinearColor::White, false);
			UStaticMeshComponent* C = Cast<AStaticMeshActor>(A)->GetStaticMeshComponent();
			UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(k == 2 ? PillarPaint : BeamPaint, A);
			M->SetScalarParameterValue(TEXT("Power"), 0);
			C->SetMaterial(0, M);
			C->SetCastShadow(false);
			A->SetActorLocation(HeliPos + Ahead * 1500);
			WarmBeams.Add(A);
		}
	}
	WarmLeft -= FMath::Min(Real, 0.05f); // 起動直後の長いコマで終わってしまわないように
	if (WarmLeft > 0) { return; }
	if (WarmTower.IsValid()) { WarmTower->Warm(false); }
	for (TWeakObjectPtr<AActor>& A : WarmBeams) { if (A.IsValid()) { A->Destroy(); } }
}

void ASmashPawn::Tick(float Dt)
{
	Super::Tick(Dt);
	const float Real = FApp::GetDeltaTime();
	WarmUp(Real);
	FrameMax = FMath::Max(FrameMax, Real); FrameSum += Real; ++FrameCount;
	CostGame += FPlatformTime::ToMilliseconds(GGameThreadTime); CostRender += FPlatformTime::ToMilliseconds(GRenderThreadTime); CostGpu += FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles());
	if (bAuto && Real > 0.05f) { UE_LOGF(LogTemp, Display, "SMASH slow frame %.0fms at t=%.2f", Real * 1000, AutoTime); }
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (Replay.IsOn())
	{
		if (bAuto) { AutoTest(Real); }
		TickReplay(PC, Real);
		return;
	}
	if (PC)
	{
		if (PC->WasInputKeyJustPressed(EKeys::V) && !bTank) { SetMode((EMode)(((int32)Mode + 1) % 3)); }
		if (PC->WasInputKeyJustPressed(EKeys::R)) { ResetTower(); }
		if (PC->WasInputKeyJustPressed(EKeys::Escape)) { UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, true); }
	}
	// 画面のボタン
	bUiClick = false;
	FScoreBoard::EDo Hover = FScoreBoard::EDo::None;
	FVector2D At; int32 ViewW = 0, ViewH = 0;
	if (PC && Mode != EMode::Keys && Cursor(PC, At))
	{
		PC->GetViewportSize(ViewW, ViewH);
		Hover = Board.Under(At, FVector2D(ViewW, ViewH));
		if (Hover != FScoreBoard::EDo::None && PC->WasInputKeyJustPressed(EKeys::LeftMouseButton))
		{
			bUiClick = true;
			UE_LOGF(LogTemp, Display, "SMASH button %d", (int32)Hover);
			if (Hover == FScoreBoard::EDo::Watch) { StartReplay(); return; }
			if (Hover == FScoreBoard::EDo::Ride) { SetRide(!bTank); }
			else if (Hover >= FScoreBoard::EDo::Arm) { Board.Pick((FScoreBoard::EWeapon)((int32)Hover - (int32)FScoreBoard::EDo::Arm)); }
			else if (Hover != FScoreBoard::EDo::NewCity) { Board.SetChallenge(Hover != FScoreBoard::EDo::Free); }
			if (Hover == FScoreBoard::EDo::Challenge || Hover == FScoreBoard::EDo::NewCity) { CityNo = NextCity(); }
			if (Hover < FScoreBoard::EDo::Ride && Hover != FScoreBoard::EDo::Free) { ResetTower(); } // 撃ち放題は、今の街のまま続ける
		}
	}
	// 倒れるビルが空中で折れた瞬間に、自動で少しの間スローにする
	AutoSlowLeft -= Real; AutoSlowWait -= Real;
	// レーザーや柱の光が出ている間と、クラスターが降り終わるまではスローにしない（長引いて、音とずれるため）
	const bool bBusy = (Beams.Num() && Beams.Last().Age < BeamHold) || (Orbits.Num() && Orbits.Last().Age < AimTime + PillarHold) || Clusters.Num() || Missiles.ContainsByPredicate([](const FMissile& M) { return M.bBomb; });
	if (bBusy) { AutoSlowLeft = 0; }
	int32 Snaps = 0, Now = 0;
	for (ATower* X : Towers) { Snaps += X->Snaps; Now += X->NumReleased(); }
	if (Snaps > SeenSnaps)
	{
		SeenSnaps = Snaps;
		if (AutoSlowWait <= 0 && !bBusy) { AutoSlowLeft = Tuning.AutoSlow; AutoSlowWait = Tuning.AutoSlow + 6; }
	}
	const float WantSlow = AutoSlowLeft > 0 || (PC && PC->IsInputKeyDown(EKeys::SpaceBar)) ? Tuning.SlowRate : 1;
	Slow = FMath::IsNearlyEqual(Slow, WantSlow, 0.005f) ? WantSlow : FMath::Lerp(Slow, WantSlow, 1 - FMath::Exp(-12 * Real));
	UGameplayStatics::SetGlobalTimeDilation(this, Slow);

	if (bAuto) { AutoTest(Real); }
	const double T0 = FPlatformTime::Seconds();
	UpdateMissiles(Dt);
	UpdateChain(Dt, Real);
	Board.Tick(Dt, Real, Towers, Missiles.Num() + Seconds.Num() + Clusters.Num() + Orbits.Num(), Hover);
	CostPawn += FPlatformTime::Seconds() - T0;

	// 外れた部材と窓の数に合わせて、崩れる音・地響き・ガラスの音を重ねる
	CrunchTimer += Real; RumbleTimer += Real;
	if (CrunchTimer > 0.14f)
	{
		CrunchTimer = 0;
		float New = Now - LastReleased, Panes = 0, Near = 0.25f;
		LastReleased = Now;
		for (ATower* X : Towers)
		{
			if (X->GlassBroken == 0 && !X->HasFallen()) { continue; }
			Panes += X->GlassBroken * Loud(X->GetActorLocation());
			if (X->GlassBroken) { Near = FMath::Max(Near, Loud(X->GetActorLocation())); }
			X->GlassBroken = 0;
		}
		Rumble = FMath::Max(Rumble * 0.86f, FMath::Clamp(FMath::Sqrt(FMath::Max(0.f, New) / 90.f), 0.f, 1.f) * Near);
		if (New >= 4) { Sound->Play(ESmash::Crunch, Tuning.Volume * Near * FMath::Clamp(FMath::Sqrt(New / 60.f), 0.15f, 0.9f)); }
		if (Panes >= 1.5f) { Sound->Play(ESmash::Glass, Tuning.Volume * FMath::Clamp(FMath::Sqrt(Panes / 40.f), 0.15f, 0.8f)); }
	}
	if (RumbleTimer > 1.0f && Rumble > 0.08f) { RumbleTimer = 0; Sound->Play(ESmash::Rumble, Tuning.Volume * Rumble); }
	Sound->Update(Real, FMath::GetMappedRangeValueClamped(FVector2f(0.2f, 1), FVector2f(0.5f, 1), Slow));

	if (Mode == EMode::Orbit) { TickOrbit(PC, Real); } else if (bTank) { TickTank(PC, Real); } else { TickHeli(PC, Real); }
	UpdateBeams(Dt); // ヘリを動かした後に。先だと、発射口から1コマ分ずれる
	const double T1 = FPlatformTime::Seconds();
	UpdateDust(Dt);
	CostDust += FPlatformTime::Seconds() - T1;
	const double T2 = FPlatformTime::Seconds();
	Replay.Record(Dt, Towers, Board.Points(), HeliPos, HeliRot, bTank, Drive.Hull);
	Board.bScene = Replay.HasScene();
	CostTape += FPlatformTime::Seconds() - T2;
}

void ASmashPawn::StartReplay()
{
	Replay.Start(Towers, Tuning);
	if (!Replay.IsOn()) { return; }
	if (bTank) { SeeThrough(false); }
	TViewAt = Tower->GetActorLocation(); TViewDist = 20000; TViewYaw = Aim.Yaw; TViewPitch = -28;
	Replay.BestView(Towers, TViewAt, TViewDist, TViewYaw, TViewPitch);
	if (FParse::Param(FCommandLine::Get(), TEXT("SameView"))) { TViewYaw = LastCamRot.Yaw; TViewPitch = LastCamRot.Pitch; TViewAt = LastCamPos + LastCamRot.Vector() * TViewDist; } // 確認用：遊んでいたときと同じ視点で流す
	ViewAt = TViewAt; ViewDist = TViewDist; ViewYaw = TViewYaw; ViewPitch = TViewPitch;
	bPressed = bBar = false; Halt(); // 見終わって戻ったら、止まったところから
	Board.Conceal(true);
	if (Banner) { Banner->SetVisibility(EVisibility::Collapsed); }
	if (Hint) { Hint->SetText(FText::FromString(TEXT("ドラッグ：回る　　スクロール：寄る・引く　　右クリック：そこを真ん中にする　　Esc：戻る"))); }
	if (APlayerController* PC = Cast<APlayerController>(GetController())) { PC->CurrentMouseCursor = EMouseCursor::Default; }
	Freeze(true);
}

/** 本物の街の計算を止める。エンジンの一時停止を使うと、画面をなめらかにする処理まで止まって、窓の模様がざらつく */
void ASmashPawn::Freeze(bool bOn)
{
	GetWorld()->bShouldSimulatePhysics = !bOn;
	for (ATower* X : Towers) { X->SetActorTickEnabled(!bOn); }
	UGameplayStatics::SetGlobalTimeDilation(this, bOn ? 0.0001f : Slow);
}

void ASmashPawn::StopReplay()
{
	Replay.Stop();
	Board.Conceal(false);
	Freeze(false);
	ShowRide(bTank);
	if (bTank) { SeeThrough(true); }
	const FVector Vel = HeliVel;
	SetMode(Mode); // 操作の説明とカーソルを戻す
	HeliVel = Vel;
}

void ASmashPawn::TickReplay(APlayerController* PC, float Real)
{
	FVector2D Mouse = LastMouse, View(1, 1);
	FReplay::EDo Hover = FReplay::EDo::None;
	if (PC && Cursor(PC, Mouse))
	{
		int32 W = 0, H = 0; PC->GetViewportSize(W, H); View = FVector2D(W, H);
		float Frac = 0;
		Hover = Replay.Under(Mouse, View, Frac);
		if (PC->WasInputKeyJustPressed(EKeys::LeftMouseButton))
		{
			if (Hover == FReplay::EDo::Bar) { bBar = true; }
			else if (Hover == FReplay::EDo::None) { bPressed = true; }
			else if (Hover != FReplay::EDo::Back) { UE_LOGF(LogTemp, Display, "SMASH replay button %d at=%.2f", (int32)Hover, Replay.At()); Replay.Press(Hover, 0); }
			LastMouse = Mouse;
		}
		if ((Hover == FReplay::EDo::Back && PC->WasInputKeyJustPressed(EKeys::LeftMouseButton)) || PC->WasInputKeyJustPressed(EKeys::Escape)) { StopReplay(); return; }
		if (!PC->IsInputKeyDown(EKeys::LeftMouseButton)) { bPressed = bBar = false; }
		if (bBar) { Replay.Press(FReplay::EDo::Bar, Replay.BarAt(Mouse, View)); }
		if (bPressed)
		{
			TViewYaw += (Mouse.X - LastMouse.X) * 0.25f;
			TViewPitch = FMath::Clamp(TViewPitch - (Mouse.Y - LastMouse.Y) * 0.2f, -85.f, 8.f);
		}
		LastMouse = Mouse;
		if (PC->WasInputKeyJustPressed(EKeys::MouseScrollUp)) { TViewDist *= 0.9f; }
		if (PC->WasInputKeyJustPressed(EKeys::MouseScrollDown)) { TViewDist *= 1.1f; }
		TViewDist = FMath::Clamp(TViewDist, 2500.f, 45000.f);
		FVector From, Dir;
		if (PC->WasInputKeyJustPressed(EKeys::RightMouseButton) && PC->DeprojectScreenPositionToWorld(Mouse.X, Mouse.Y, From, Dir)) 
		{
			// 横へずらすだけにする（前後には動かさない）
			const FVector Fwd = FRotator(TViewPitch, TViewYaw, 0).Vector(), Hit = Replay.PickAt(Towers, From, Dir);
			if (FMath::Abs(Hit.X) < City::Wide + 6000 && Hit.Y > City::Quay - 12000 && Hit.Y < City::RowY(City::Rows - 1) + 8000)
			{
				TViewDist = FMath::Clamp((Hit - GetActorLocation()) | Fwd, 4000.0, 45000.0);
				TViewAt = Hit;
			}
		}
	}
	const float K = 1 - FMath::Exp(-14 * Real), Slide = 1 - FMath::Exp(-5 * Real);
	ViewYaw += (TViewYaw - ViewYaw) * K; ViewPitch += (TViewPitch - ViewPitch) * K; ViewDist += (TViewDist - ViewDist) * Slide;
	ViewAt = FMath::Lerp(ViewAt, TViewAt, (double)Slide);
	const FRotator R(ViewPitch, ViewYaw, 0);
	FVector P = ViewAt - R.Vector() * ViewDist;
	P.Z = FMath::Max(P.Z, City::Surface(P.Y) + 150);
	PlaceCamera(P, R, Real);
	Replay.Play(Real, P, ViewAt, R, Hover);
	FVector At = HeliPos; FRotator Turn = HeliRot;
	bool bT = bTank; FQuat Hull = Drive.Hull;
	Replay.HeliAt(At, Turn, bT, Hull);
	ShowRide(bT);
	if (bT) { PoseTank(At, Turn, Hull); } else { Heli->SetActorLocationAndRotation(At, Turn); }
	Sound->Update(Real, Replay.Pitch());
}
