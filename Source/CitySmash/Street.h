#pragma once
#include "CoreMinimal.h"
#include "City.h"

class UInstancedStaticMeshComponent;
class UStaticMesh;

/** 通りにある物（車・木・街灯）と道の線。止まっている間は計算しない。爆発や崩れる瓦礫に近い物だけ、簡単な動きで飛ばす。 */
class FStreet
{
public:
	/** 通りの真ん中のX（左から）。真ん中だけが広い大通り */
	static constexpr int32 NumAve = City::Cols + 1, Mid = City::Cols / 2;
	static double AveX(int32 k) { return k == Mid ? 0 : (k - Mid) * 3500 + (k < Mid ? -900 : 900); }
	static double AveHalf(int32 k) { return k == Mid ? 850 : 300; }
	static constexpr double Curb = 1110; // 列の中心から歩道の端まで

	void Begin(UWorld* World);
	/** 飛んだ物を元の場所へ戻す */
	void Reset();
	/** 公園の木を植え替える（At=敷地の中心） */
	void SetParks(const TArray<FVector>& At);
	/** 目玉の建物の広場と重なる車・木・街灯を隠す（前に隠した物は戻す） */
	void Clear(const TArray<FBox2D>& Areas);
	void Kick(const FVector& P, double Radius, double Speed);
	void Tick(float Dt);
	/** 車のライトと街灯の明るさ（0=昼は消す） */
	void SetNight(float Lit);
	int32 Num() const { return Things.Num(); }
	int32 Kicked = 0; // 飛んだ数（確認用）

	// 見直し（Replay.cpp）。飛んだ物の道筋を残し、後で同じ時刻の場所へ置く
	struct FSpot { double T; FVector3f P; FQuat4f Q; };
	struct FPath { TArray<FSpot> Spots; int32 Shown = -2; };
	TMap<int32, FPath> Tape; double Clock = 0;
	void Stash() { bTape = false; for (auto& K : Tape) { K.Value.Shown = -2; } }
	/** 飛んだ物を、今の本当の場所へ戻す */
	void Unstash();
	void ShowTape(double T);

private:
	struct FThing { int32 Mesh, Index; FVector Half; FTransform Home, Now; FVector Vel = FVector::ZeroVector, Spin = FVector::ZeroVector; float Heavy = 1, Age = 0; bool bMoving = false, bMoved = false; int32 Pool = INDEX_NONE; bool bHidden = false; };
	int32 AddMesh(AActor* Owner, UStaticMesh* Mesh, bool bShadow);
	void Put(int32 Mesh, const FVector& Base, double Yaw, const FVector& Half, float Heavy, double Scale = 1);
	/** 地面に落ちる明かり。飛ばされた物の分は消す */
	void SetPool(const FThing& T, bool bOn);
	TWeakObjectPtr<UInstancedStaticMeshComponent> Pools;
	int32 LampMesh = INDEX_NONE;
	TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>> Meshes;
	TArray<FThing> Things;
	TArray<int32> Moving;
	bool bTape = true;
	void Note(int32 i);
	static constexpr int32 PerPark = 11, MaxParks = 120;
	int32 FirstPark = 0; // 公園用に取ってある木の、最初の番号
};
