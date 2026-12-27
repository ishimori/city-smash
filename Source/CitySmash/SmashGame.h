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

/** ビルの周りを回るカメラ。クリックでミサイルを撃つ。 */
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
	AActor* SpawnShape(const TCHAR* Mesh, const FVector& Pos, const FVector& Scale, const FLinearColor& Color, bool bCollide);

	UPROPERTY() TObjectPtr<class UCameraComponent> Camera;
	UPROPERTY() TObjectPtr<ATower> Tower;
	UPROPERTY() TArray<TObjectPtr<AActor>> Keep;
	TArray<FMissile> Missiles;
	struct FFlash { TWeakObjectPtr<AActor> Actor; float Age = 0; };
	TArray<FFlash> Flashes;
	FTuning Tuning;

	float Yaw = 35, Pitch = -8, Dist = 17000, TYaw = 35, TPitch = -8, TDist = 17000;
	bool bPressed = false; float Dragged = 0; FVector2D LastMouse = FVector2D::ZeroVector, PressMouse = FVector2D::ZeroVector;

	// 自動確認用（-Auto="秒,方位,高さ;…" -Shots="秒,秒…" -ShotDir=…）
	struct FAutoShot { float Time, Yaw, Z; };
	TArray<FAutoShot> AutoFire; TArray<float> AutoShots; FString ShotDir; float AutoTime = 0; bool bAuto = false;
	float FrameMax = 0, FrameSum = 0; int32 FrameCount = 0;
};
