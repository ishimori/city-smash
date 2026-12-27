#pragma once
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "Tower.h"
#include "SmashGame.generated.h"

UCLASS()
class ASmashGameMode : public AGameModeBase
{
	GENERATED_BODY()
public:
	ASmashGameMode();
	virtual void StartPlay() override;
};

/** ヘリを操縦して撃つ。Vでビルの周りを回るカメラに切り替わる。 */
UCLASS()
class ASmashPawn : public APawn
{
	GENERATED_BODY()
public:
	ASmashPawn();
	virtual void BeginPlay() override;
	virtual void Tick(float Dt) override;

private:
	struct FMissile { TObjectPtr<AActor> Actor; FVector Pos, Vel; float Life = 0; };
	void ResetTower();
	void Fire(const FVector& From, const FVector& Dir);
	void UpdateMissiles(float Dt);
	void AutoTest(float Dt);
	void MakeHeli();
	void SetHeliMode(bool bOn);
	void Explode(const FVector& P);
	void TickHeli(APlayerController* PC, float Real);
	void TickOrbit(APlayerController* PC, float Real);
	void PlaceCamera(const FVector& P, FRotator R, float Real);
	AActor* SpawnShape(const TCHAR* Mesh, const FVector& Pos, const FVector& Scale, const FLinearColor& Color, bool bCollide);

	UPROPERTY() TObjectPtr<class UCameraComponent> Camera;
	UPROPERTY() TObjectPtr<ATower> Tower;
	UPROPERTY() TObjectPtr<class USmashSound> Sound;
	UPROPERTY() TObjectPtr<AActor> Heli;
	UPROPERTY() TObjectPtr<USceneComponent> Rotor;
	UPROPERTY() TObjectPtr<USceneComponent> TailRotor;
	TSharedPtr<class STextBlock> Hint, Reticle;
	UPROPERTY() TArray<TObjectPtr<AActor>> Keep;
	TArray<FMissile> Missiles;
	struct FFlash { TWeakObjectPtr<AActor> Actor; float Age = 0; };
	TArray<FFlash> Flashes;
	FTuning Tuning;

	bool bHeli = true;
	FVector HeliPos = FVector::ZeroVector, HeliVel = FVector::ZeroVector;
	FRotator Aim = FRotator::ZeroRotator, HeliRot = FRotator::ZeroRotator;
	float Pod = 1;                 // 左右の発射口を交互に使う
	float Slow = 1;                // 今の時間の進み方（1が普通）
	float Shake = 0, ShakeTime = 0;
	float MouseWait = 0; FVector2D AutoMouse = FVector2D::ZeroVector;
	int32 LastReleased = 0; float CrunchTimer = 0;

	float Yaw = 35, Pitch = -8, Dist = 17000, TYaw = 35, TPitch = -8, TDist = 17000;
	bool bPressed = false; float Dragged = 0; FVector2D LastMouse = FVector2D::ZeroVector, PressMouse = FVector2D::ZeroVector;

	// 自動確認用（-Auto="秒,方位,高さ;…" -Keys="秒,キー,値;…" -Shots="秒,秒…" -ShotDir=… -Record）。秒はスローに関係なく実時間
	struct FAutoShot { float Time, Yaw, Z; };
	struct FAutoKey { float Time; FKey Key; float Value; };
	TArray<FAutoKey> AutoKeys;
	TArray<FAutoShot> AutoFire; TArray<float> AutoShots; FString ShotDir; float AutoTime = 0; bool bAuto = false;
	float FrameMax = 0, FrameSum = 0; int32 FrameCount = 0;
};
