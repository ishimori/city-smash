#pragma once
#include "CoreMinimal.h"

class UInstancedStaticMeshComponent;

/** 土煙。やわらかい煙の板をたくさん出し、広がりながら薄くする。 */
class FDust
{
public:
	void Begin(UWorld* World);
	void Clear() { Puffs.Reset(); }
	void Add(const FVector& Pos, const FVector& Vel, float Size, float Grow, float Life, float Amount, float Bright = 1);
	void Tick(float Dt, const FVector& Eye, const FRotator& View);
	int32 Num() const { return Puffs.Num(); }

private:
	static constexpr int32 Max = 400;
	struct FPuff { FVector Pos, Vel; float Size, Grow, Life, Amount, Bright, Age = 0, Roll = 0, Spin = 0, Seed = 0, Far = 0; };
	TArray<FPuff> Puffs;
	TWeakObjectPtr<UInstancedStaticMeshComponent> Mesh;
};
