#pragma once
#include "Components/ActorComponent.h"
#include "SmashSound.generated.h"

/** 仮の音。素材は使わず、起動時に計算で作った波形を鳴らす。 */
UCLASS()
class USmashSound : public UActorComponent
{
	GENERATED_BODY()
public:
	void Boom(float Volume) { Play(BoomPcm, Volume); }
	void Crunch(float Volume) { Play(CrunchPcm, Volume); }
	/** スロー中は低く間のびした音にする */
	void Update(float RealDt, float Pitch);
	virtual void BeginPlay() override;

private:
	void Play(const TArray<int16>& Pcm, float Volume);
	struct FVoice { float Left = 0, Jitter = 1; };
	UPROPERTY() TArray<TObjectPtr<class UAudioComponent>> Playing;
	TArray<FVoice> Voices;
	TArray<int16> BoomPcm, CrunchPcm;
	float CurrentPitch = 1;
};
