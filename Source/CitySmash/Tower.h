#pragma once
#include "GameFramework/Actor.h"
#include "Tower.generated.h"

class UGeometryCollection;
class UGeometryCollectionComponent;

struct FTuning
{
	int32 Floors = 22;
	float BlastRadius = 700, ColumnCapacity = 1.3f, FailSpeed = 3, ElementStrength = 1.5e5f, ShardStrength = 6e4f;
	float BlastSpeed = 1400, MinImpactSpeed = 15, MissileSpeed = 14000, Gravity = 2.5f, CrackSpread = 0.95f, SnapAngle = 24;
	float HeliSpeed = 5000, HeliClimb = 3000, AimSpeed = 2.3f, SlowRate = 0.2f, Shake = 1, Volume = 0.8f, AutoSlow = 3;
	void Load();
};

/** 箱の部材（柱・床・外壁）でできたビル。崩れる物理はChaos、柱が支えきれるかの判定は自前。 */
UCLASS()
class ATower : public AActor
{
	GENERATED_BODY()
public:
	ATower();
	void Build(const FTuning& InTuning);
	virtual void Tick(float Dt) override;

	/** 線分が最初に部材へ当たる位置（Tは0〜1） */
	bool Trace(const FVector& A, const FVector& B, float& OutT, bool bStandingOnly = false) const;
	/** これまでに外れた部材の数（崩れる音の大きさに使う） */
	int32 NumReleased() const;
	/** まだ立っている部材の割合（0〜1） */
	float StandingRatio() const;
	/** 倒れる塊が途中で折れた回数 */
	int32 Snaps = 0;
	void Blast(const FVector& Center, const FVector& Dir);
	float Height() const { return Tuning.Floors * 350.f; }
	FString Status() const;

private:
	enum class EKind : uint8 { Foundation, Column, Slab, Panel };
	struct FElement
	{
		EKind Kind; int32 Storey; FVector Center, Half; float Mass = 0;
		int32 Bone = INDEX_NONE; TArray<int32> Shards; TArray<int32> Links;
		float Damage = 0; bool bStanding = true; bool bReleased = false;
	};
	struct FPending { int32 Delay; TFunction<void()> Run; };

	void MakeElements();
	void MakeCollection();
	void ReadState();
	struct FFalling { int32 Bottom, Top; float Angle; };
	void Solve(float Dt);
	void SnapFalling();
	/** Release=つながりから外す部材、Upper=残りから丸ごと切り離す上側の部材 */
	void Break(const TArray<int32>& Release, const TArray<int32>& Upper);

	UPROPERTY() TObjectPtr<UGeometryCollection> Collection;
	UPROPERTY() TObjectPtr<UGeometryCollectionComponent> Comp;
	FTuning Tuning;
	TArray<FElement> Elements;
	TArray<FTransform3f> RestCS;
	TArray<FPending> Pending;
	TArray<FFalling> Falling;
	float SolveTimer = 0;
	bool bTouched = false;
};
