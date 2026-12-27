#pragma once
#include "Components/ActorComponent.h"
#include "SmashSound.generated.h"

/** 発射・爆発・崩れる・地響き・倒れ始め（ぶつかり）・ガラス・レーザー・降ってくる音・衛星からの一撃・溶ける */
enum class ESmash : uint8 { Launch, Boom, Crunch, Rumble, Thud, Glass, Laser, Fall, Orbit, Melt, Num };

/** 音。素材は使わず、起動時に計算で作った波形を鳴らす。種類ごとに少しずつ違う波形を持つ。 */
UCLASS()
class USmashSound : public UActorComponent
{
	GENERATED_BODY()
public:
	/** Cut=これより高い音を落とす（Hz。0で落とさない） */
	void Play(ESmash Kind, float Volume, float Cut = 0);
	/** スロー中は低く間のびした音にする */
	void Update(float RealDt, float Pitch);
	virtual void BeginPlay() override;
	// 見直し（Replay.cpp）。鳴らした音を時刻つきで残す
	struct FNote { double T; ESmash Kind; float Volume, Cut; };
	TArray<FNote> Tape; double Clock = 0; bool bTape = true;

private:
	struct FVoice { ESmash Kind; float Left = 0, Jitter = 1, Volume = 0; };
	void Drop(int32 i);
	UPROPERTY() TArray<TObjectPtr<class UAudioComponent>> Playing;
	UPROPERTY() TObjectPtr<UObject> Limiter;
	TArray<FVoice> Voices;
	TArray<TArray<int16>> Pcm[(int32)ESmash::Num];
	int32 Last[(int32)ESmash::Num] = {};
	float CurrentPitch = 1;
};
