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

private:
	static constexpr int32 Max = 640;
	struct FPuff { FVector Pos, Vel; float Size, Grow, Life, Amount, Bright, Hot = 0, Age = 0, Roll = 0, Spin = 0, Seed = 0, Far = 0; bool bSpark = false; };
	TArray<FPuff> Puffs;
	TWeakObjectPtr<UInstancedStaticMeshComponent> Mesh;
};
