#pragma once
#include "CoreMinimal.h"

class UInstancedStaticMeshComponent;

/** 土煙・炎・火花。やわらかい板をたくさん出し、広がりながら薄くする。 */
class FDust
{
public:
	void Begin(UWorld* World);
	void Clear() { Puffs.Reset(); }
	void Add(const FVector& Pos, const FVector& Vel, float Size, float Grow, float Life, float Amount, float Bright = 1, float Hot = 0);
	/** 爆発の火花。落ちながら消える */
	void Spark(const FVector& Pos, const FVector& Vel, float Life);
	float Light = 1; // まわりの明るさ。夜は煙を暗くする（炎と火花はそのまま）
	void Tick(float Dt, const FVector& Eye, const FRotator& View);
	int32 Num() const { return Puffs.Num(); }

	struct FPuff { FVector Pos, Vel; float Size, Grow, Life, Amount, Bright, Hot = 0, Age = 0, Roll = 0, Spin = 0, Seed = 0, Far = 0; bool bSpark = false; };
	// 見直し（Replay.cpp）。出した煙と火花を時刻つきで残し、後で同じように出す
	struct FNote { double T; FPuff Puff; };
	TArray<FNote> Tape; double Clock = 0;
	/** 今の煙をしまって、見直し用に空ける／元へ戻す */
	void Stash() { Kept = MoveTemp(Puffs); Puffs.Reset(); bTape = false; }
	void Unstash() { Puffs = MoveTemp(Kept); bTape = true; }
	/** その時刻に漂っていた煙を、全部作り直す */
	void ShowTape(double T);
	/** Fromの後、Toまでに出た煙を足す */
	void AddTape(double From, double To);

private:
	static constexpr int32 Max = 640;
	/** Dt秒だけ動かす。消えたら false */
	static bool Step(FPuff& P, float Dt);
	bool bTape = true;
	TArray<FPuff> Puffs, Kept;
	TWeakObjectPtr<UInstancedStaticMeshComponent> Mesh;
};
