#include "SmashSound.h"
#include "Components/AudioComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundWaveProcedural.h"

static constexpr int32 Rate = 44100;

/** 音割れしない大きさにそろえて16ビットにする */
static TArray<int16> ToPcm(const TArray<float>& In)
{
	float Peak = 1e-6f;
	for (float V : In) { Peak = FMath::Max(Peak, FMath::Abs(V)); }
	TArray<int16> Out; Out.Reserve(In.Num());
	for (float V : In) { Out.Add((int16)(V / Peak * 30000)); }
	return Out;
}

void USmashSound::BeginPlay()
{
	Super::BeginPlay();
	FRandomStream Rng(7);
	{
		// 爆発：最初に鋭い音、すぐにこもっていく雑音＋下がっていく低い音
		TArray<float> S; S.SetNumZeroed(Rate * 26 / 10);
		float L1 = 0, L2 = 0; double Phase = 0;
		for (int32 i = 0; i < S.Num(); ++i)
		{
			const float T = (float)i / Rate;
			const float K = 1 - FMath::Exp(-2 * PI * (260 + 6500 * FMath::Exp(-T * 11)) / Rate);
			L1 += (Rng.FRandRange(-1.f, 1.f) - L1) * K; L2 += (L1 - L2) * K;
			Phase += 2 * PI * (42 + 90 * FMath::Exp(-T * 9)) / Rate;
			const float Noise = L2 * (3.2f + 5 * (1 - FMath::Exp(-T * 6))) * FMath::Exp(-T * 2.3f);
			const float Sub = FMath::Sin(Phase) * FMath::Exp(-T * 3.2f);
			S[i] = FMath::Tanh(2.4f * (Noise + Sub)) * (1 - FMath::Exp(-T * 900)) * FMath::Clamp((2.6f - T) * 3, 0.f, 1.f);
		}
		BoomPcm = ToPcm(S);
	}
	{
		// 崩れる音：低い雑音の粒をばらばらに重ねる
		TArray<float> S; S.SetNumZeroed(Rate * 18 / 10);
		for (int32 g = 0; g < 70; ++g)
		{
			const int32 At = Rng.RandRange(0, S.Num() - Rate / 3);
			const float Cut = Rng.FRandRange(180.f, 1400.f), Amp = Rng.FRandRange(0.2f, 1.f) * FMath::Sqrt(400 / Cut), Fall = Rng.FRandRange(14.f, 40.f);
			const float K = 1 - FMath::Exp(-2 * PI * Cut / Rate);
			float L1 = 0, L2 = 0;
			for (int32 i = 0; i < Rate / 3; ++i)
			{
				const float T = (float)i / Rate;
				L1 += (Rng.FRandRange(-1.f, 1.f) - L1) * K; L2 += (L1 - L2) * K;
				S[At + i] += L2 / FMath::Sqrt(K) * Amp * FMath::Exp(-T * Fall) * (1 - FMath::Exp(-T * 500));
			}
		}
		for (int32 i = 0; i < S.Num(); ++i) { S[i] *= FMath::Min(1.f, (float)(S.Num() - i) / Rate * 1.5f); }
		CrunchPcm = ToPcm(S);
	}
}

void USmashSound::Play(const TArray<int16>& Pcm, float Volume)
{
	if (Volume < 0.02f || Pcm.Num() == 0) { return; }
	if (Playing.Num() >= 14)
	{
		if (Playing[0]) { Playing[0]->Stop(); Playing[0]->DestroyComponent(); }
		Playing.RemoveAt(0); Voices.RemoveAt(0);
	}
	USoundWaveProcedural* W = NewObject<USoundWaveProcedural>(this);
	W->SetSampleRate(Rate);
	W->NumChannels = 1;
	W->Duration = (float)Pcm.Num() / Rate;
	W->bLooping = false;
	W->QueueAudio((const uint8*)Pcm.GetData(), Pcm.Num() * sizeof(int16));
	const float Jitter = FMath::FRandRange(0.88f, 1.12f); // 毎回同じ音に聞こえないように少し変える
	if (UAudioComponent* C = UGameplayStatics::SpawnSound2D(this, W, Volume * 2.2f, Jitter * CurrentPitch, 0, nullptr, false, false))
	{
		Playing.Add(C);
		Voices.Add({ (float)Pcm.Num() / Rate, Jitter });
	}
}

void USmashSound::Update(float RealDt, float Pitch)
{
	CurrentPitch = Pitch;
	for (int32 i = Playing.Num() - 1; i >= 0; --i)
	{
		FVoice& V = Voices[i];
		V.Left -= RealDt * V.Jitter * Pitch;
		if (V.Left < -0.3f || !Playing[i])
		{
			if (Playing[i]) { Playing[i]->Stop(); Playing[i]->DestroyComponent(); }
			Playing.RemoveAt(i); Voices.RemoveAt(i);
			continue;
		}
		Playing[i]->SetPitchMultiplier(V.Jitter * Pitch);
	}
}
