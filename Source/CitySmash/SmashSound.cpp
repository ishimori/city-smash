#include "SmashSound.h"
#include "AudioMixerBlueprintLibrary.h"
#include "Components/AudioComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundWaveProcedural.h"
#include "SubmixEffects/AudioMixerSubmixEffectDynamicsProcessor.h"

namespace
{
	constexpr int32 Rate = 44100;
	/** 種類ごとの音量と、同時に鳴らす数の上限。足し合わせて大きすぎる分は、最後の抑え（BeginPlay）が受け持つ */
	struct FMix { float Gain; int32 Max; };
	constexpr FMix Mix[(int32)ESmash::Num] = { { 0.8f, 3 }, { 1.7f, 4 }, { 0.9f, 5 }, { 0.9f, 3 }, { 1.2f, 3 }, { 0.85f, 4 }, { 1.1f, 2 }, { 0.6f, 2 }, { 1.5f, 1 }, { 2.0f, 2 } };

	/** 低い音だけを通す（2段） */
	struct FLow
	{
		float A = 0, B = 0;
		float Run(float X, float Hz) { const float K = 1 - FMath::Exp(-2 * PI * Hz / Rate); A += (X - A) * K; B += (A - B) * K; return B; }
	};

	/** 大きさをそろえて16ビットにする */
	TArray<int16> ToPcm(const TArray<float>& In)
	{
		float Peak = 1e-6f;
		for (float V : In) { Peak = FMath::Max(Peak, FMath::Abs(V)); }
		TArray<int16> Out; Out.Reserve(In.Num());
		for (float V : In) { Out.Add((int16)(V / Peak * 30000)); }
		return Out;
	}

	TArray<float> Silence(float Seconds) { TArray<float> S; S.SetNumZeroed(FMath::RoundToInt32(Rate * Seconds)); return S; }
	/** 終わりがぷつっと切れないようにする */
	void FadeOut(TArray<float>& S, float Seconds) { const int32 N = Rate * Seconds; for (int32 i = 0; i < N; ++i) { S[S.Num() - 1 - i] *= (float)i / N; } }
	float Noise(FRandomStream& R) { return R.FRandRange(-1.f, 1.f); }

	/** 雑音の粒を1つ足す */
	void Grain(TArray<float>& S, FRandomStream& R, float At, float Hz, float Amp, float Fall, float Attack = 500)
	{
		FLow L; const int32 From = At * Rate, N = FMath::Min<int32>(S.Num() - From, Rate * 6 / Fall);
		const float Level = Amp / FMath::Sqrt(FMath::Min(1.f, Hz / 4000)); // 低い粒も同じくらいの大きさに聞こえるように
		for (int32 i = 0; i < N; ++i) { const float T = (float)i / Rate; S[From + i] += L.Run(Noise(R), Hz) * Level * FMath::Exp(-T * Fall) * (1 - FMath::Exp(-T * Attack)); }
	}

	/** 発射：しゅっと出て遠ざかる */
	TArray<float> MakeLaunch(FRandomStream& R)
	{
		TArray<float> S = Silence(1.1f);
		FLow Hi, Lo, Deep;
		for (int32 i = 0; i < S.Num(); ++i)
		{
			const float T = (float)i / Rate, X = Noise(R), Top = 700 + 5200 * FMath::Exp(-T * 5);
			const float Band = Hi.Run(X, Top) - Lo.Run(X, Top * 0.22f);
			S[i] = (Band * 1.6f + Deep.Run(X, 130) * 7 * FMath::Exp(-T * 6)) * (1 - FMath::Exp(-T * 160)) * FMath::Exp(-T * 3.6f);
		}
		FadeOut(S, 0.2f);
		return S;
	}

	/** 爆発：鋭い出だし、すぐにこもる雑音、下がっていく低い音、ビルに跳ね返るこだま */
	TArray<float> MakeBoom(FRandomStream& R)
	{
		TArray<float> Dry = Silence(3.4f);
		const float Low = R.FRandRange(50.f, 60.f), Drop = R.FRandRange(95.f, 130.f), Tail = R.FRandRange(1.9f, 2.5f);
		FLow Body, Edge; double Phase = 0;
		for (int32 i = 0; i < Dry.Num(); ++i)
		{
			const float T = (float)i / Rate, X = Noise(R);
			Phase += 2 * PI * (Low + Drop * FMath::Exp(-T * 9)) / Rate;
			const float Crack = (X - Edge.Run(X, 1400)) * FMath::Exp(-T * 42) * 1.3f;
			const float Roar = Body.Run(Noise(R), 200 + 6500 * FMath::Exp(-T * 10)) * (3.2f + 5.5f * (1 - FMath::Exp(-T * 6))) * FMath::Exp(-T * Tail) * 1.25f;
			const float Sub = FMath::Sin(Phase) * FMath::Exp(-T * 2.6f) * 1.25f;
			Dry[i] = FMath::Tanh(2.2f * (Roar + Sub + Crack)) * (1 - FMath::Exp(-T * 1500)) * FMath::Exp(-T * 0.9f);
		}
		for (int32 k = 0; k < 9; ++k) { Grain(Dry, R, 0.25f + R.FRand() * 1.6f, R.FRandRange(300.f, 1800.f), 0.35f, 22); } // 降ってくる破片
		TArray<float> S = Dry;
		for (const FVector3f& E : { FVector3f(0.13f, 0.30f, 1500), FVector3f(0.31f, 0.22f, 900), FVector3f(0.52f, 0.15f, 600) })
		{
			FLow L; const int32 D = (E.X + R.FRandRange(-0.02f, 0.02f)) * Rate;
			for (int32 i = D; i < S.Num(); ++i) { S[i] += L.Run(Dry[i - D], E.Z) * E.Y; }
		}
		FadeOut(S, 0.8f);
		return S;
	}

	/** 崩れる：コンクリートが割れてぶつかる粒 */
	TArray<float> MakeCrunch(FRandomStream& R)
	{
		TArray<float> S = Silence(1.7f);
		for (int32 g = 0; g < 85; ++g) { Grain(S, R, R.FRand() * R.FRand() * 1.4f, 250 * FMath::Pow(12.f, R.FRand()), R.FRandRange(0.15f, 0.8f), R.FRandRange(16.f, 60.f)); }
		for (int32 g = 0; g < 7; ++g) { Grain(S, R, R.FRand() * 1.1f, 7000, R.FRandRange(0.5f, 1.f), 110, 4000); } // ばきっという割れ
		for (int32 g = 0; g < 6; ++g) { Grain(S, R, R.FRand() * 1.2f, 110, 0.9f, 12, 200); }
		FadeOut(S, 0.4f);
		return S;
	}

	/** 地響き：前後の音と重なって続いて聞こえるように、山なりの大きさにする */
	TArray<float> MakeRumble(FRandomStream& R)
	{
		TArray<float> S = Silence(2.4f);
		FLow Deep, Grit, Wobble;
		for (int32 i = 0; i < S.Num(); ++i)
		{
			const float X = Noise(R), W = 1 + FMath::Clamp(Wobble.Run(Noise(R), 7) * 60, -0.6f, 0.9f);
			S[i] = (Deep.Run(X, 150) * 6 + Grit.Run(X, 520) * 2.4f) * W * FMath::Square(FMath::Sin(PI * i / S.Num()));
		}
		return S;
	}

	/** 倒れ始め・ぶつかり：ずしんと沈む低い音 */
	TArray<float> MakeThud(FRandomStream& R)
	{
		TArray<float> S = Silence(1.8f);
		FLow L; double Phase = 0; const float Base = R.FRandRange(46.f, 56.f);
		for (int32 i = 0; i < S.Num(); ++i)
		{
			const float T = (float)i / Rate;
			Phase += 2 * PI * (Base + 55 * FMath::Exp(-T * 7)) / Rate;
			S[i] = FMath::Tanh(1.8f * (FMath::Sin(Phase) * FMath::Exp(-T * 2.8f) + L.Run(Noise(R), 260) * 4.5f * FMath::Exp(-T * 5))) * (1 - FMath::Exp(-T * 250));
		}
		for (int32 g = 0; g < 14; ++g) { Grain(S, R, 0.03f + R.FRand() * 0.7f, R.FRandRange(300.f, 1500.f), 0.22f, 26); }
		FadeOut(S, 0.5f);
		return S;
	}

	/** ガラス：一斉に割れてから、ばらばらと降る */
	TArray<float> MakeGlass(FRandomStream& R)
	{
		TArray<float> S = Silence(1.6f);
		FLow L;
		for (int32 i = 0; i < Rate / 4; ++i) { const float T = (float)i / Rate, X = Noise(R); S[i] += (X - L.Run(X, 3000)) * FMath::Exp(-T * 34) * 0.8f * (1 - FMath::Exp(-T * 2500)); }
		for (int32 g = 0; g < 130; ++g)
		{
			const float At = FMath::Min(1.25f, -FMath::Loge(FMath::Max(0.01f, R.FRand())) * 0.28f), Hz = 2100 * FMath::Pow(4.2f, R.FRand());
			const float Amp = (0.05f + 0.35f * FMath::Square(R.FRand())) * FMath::Exp(-At * 0.9f), Fall = R.FRandRange(22.f, 95.f);
			const int32 From = At * Rate, N = FMath::Min<int32>(S.Num() - From, Rate * 6 / Fall);
			const float W = 2 * PI * Hz / Rate, P = R.FRand() * 6;
			for (int32 i = 0; i < N; ++i) { S[From + i] += (FMath::Sin(W * i + P) + 0.5f * FMath::Sin(W * 1.483f * i)) * Amp * FMath::Exp(-Fall * i / Rate); }
		}
		FadeOut(S, 0.3f);
		return S;
	}

	/** 衛星からの一撃：1.6秒かけて高まり、どーんと落ちて2.4秒とどろき、長く響いて消える */
	TArray<float> MakeOrbit(FRandomStream& R)
	{
		TArray<float> Dry = Silence(8.5f);
		constexpr float Aim = 1.6f, Hold = 2.4f;
		FLow Hum, Air, Body, Deep, Top; double A = 0, B = 0.4, C = 0; const float Tune = R.FRandRange(0.97f, 1.03f);
		auto Saw = [](double P) { return (float)(2 * (P - FMath::FloorToDouble(P)) - 1); };
		for (int32 i = 0; i < Dry.Num(); ++i)
		{
			const float T = (float)i / Rate, X = Noise(R);
			if (T < Aim)
			{
				// ため：音程と明るさが上がっていき、落ちる直前に一瞬だけ静かになる
				const float U = T / Aim, Hz = Tune * (110 + 520 * U * U);
				A += Hz / Rate; B += Hz * 1.008 / Rate;
				const float Gate = FMath::Min(1.f, (Aim - T) / 0.09f);
				Dry[i] = (Hum.Run(Saw(A) + Saw(B), 300 + 2600 * U * U) * 0.22f + FMath::Sin(4 * PI * A) * 0.08f + Air.Run(X, 500 + 3500 * U) * 0.25f * U) * FMath::Square(U) * Gate;
				continue;
			}
			const float S = T - Aim, After = FMath::Max(0.f, S - Hold), Fade = FMath::Exp(-After * 1.15f);
			C += Tune * (34 + 90 * FMath::Exp(-S * 7)) / Rate;
			A += Tune * 62 * (0.6f + 0.4f * Fade) / Rate; B += Tune * 62.6 * (0.6f + 0.4f * Fade) / Rate;
			const float Hit = Top.Run(X, 7000) * 1.6f * FMath::Exp(-S * 9);
			const float Roar = Body.Run(X, 260 + 1500 * FMath::Exp(-S * 2.2f)) * 2.6f + Deep.Run(X, 70) * 7;
			const float Tone = Hum.Run(Saw(A) + Saw(B), 500 + 1400 * Fade) * 0.5f;
			Dry[i] = FMath::Tanh(Hit + (Roar + Tone + FMath::Sin(2 * PI * C) * 1.2f) * Fade * (0.75f + 0.5f * FMath::Exp(-S * 3))) * (1 - FMath::Exp(-S * 400));
		}
		TArray<float> S = Dry;
		for (const FVector3f& E : { FVector3f(0.23f, 0.30f, 1300), FVector3f(0.51f, 0.24f, 800), FVector3f(0.93f, 0.19f, 550), FVector3f(1.5f, 0.13f, 380) })
		{
			FLow L; const int32 Late = E.X * Rate;
			for (int32 i = Late; i < S.Num(); ++i) { S[i] += L.Run(Dry[i - Late], E.Z) * E.Y; }
		}
		FadeOut(S, 2);
		return S;
	}

	/** 溶ける音：ジュワーッと一気に立ち上がり、ぷつぷつ・ぼこぼこ言いながら細く長く消える */
	TArray<float> MakeMelt(FRandomStream& R)
	{
		TArray<float> S = Silence(7.f);
		FLow Dull, Sharp, Wave; const float Tune = R.FRandRange(0.9f, 1.1f);
		for (int32 i = 0; i < S.Num(); ++i)
		{
			const float T = (float)i / Rate, X = Noise(R);
			const float Loud = (1 - FMath::Exp(-T * 9)) * (0.85f * FMath::Exp(-T * 0.3f) + 0.4f * FMath::Exp(-T * 2.5f));
			const float Hiss = Sharp.Run(X, (8500 - 900 * T) * Tune) - Dull.Run(X, (1500 - 130 * T) * Tune); // 低い所を抜いた、湯気の音
			S[i] = Hiss * Loud * (0.75f + FMath::Clamp(Wave.Run(Noise(R), 14) * 12, -0.4f, 0.6f));
		}
		for (int32 k = 0; k < 170; ++k) { const float At = 0.15f + 6 * FMath::Square(R.FRand()); Grain(S, R, At, R.FRandRange(1800.f, 5200.f), R.FRandRange(0.1f, 0.4f) * FMath::Exp(-At * 0.3f), 160); }
		// 泡：音程が上がって、ぽこっとはじける
		for (int32 k = 0; k < 46; ++k)
		{
			const float At = 0.5f + 5.5f * R.FRand(), Hz = R.FRandRange(70.f, 190.f), Long = R.FRandRange(0.07f, 0.16f), Amp = R.FRandRange(0.12f, 0.34f) * FMath::Exp(-At * 0.22f);
			double P = 0;
			for (int32 i = 0; i < Long * Rate && At * Rate + i < S.Num(); ++i)
			{
				const float U = i / (Long * Rate);
				P += Hz * (1 + 1.3f * U * U) / Rate;
				S[(int32)(At * Rate) + i] += FMath::Sin(2 * PI * P) * FMath::Sin(PI * U) * Amp;
			}
		}
		FadeOut(S, 2);
		return S;
	}

	/** 降ってくる音：ぱぱぱっと分かれて、いくつもの笛がヒューーッと下がっていく */
	TArray<float> MakeFall(FRandomStream& R)
	{
		TArray<float> S = Silence(2.4f);
		for (int32 k = 0; k < 6; ++k) { Grain(S, R, 0.045f * k + R.FRandRange(0.f, 0.02f), 2600, 0.5f, 38); }
		for (int32 k = 0; k < 7; ++k)
		{
			const float Top = R.FRandRange(1500.f, 2300.f), End = Top * R.FRandRange(0.30f, 0.42f), Long = R.FRandRange(1.2f, 2.1f), At = 0.06f * k, Wave = R.FRandRange(5.f, 9.f);
			double P = R.FRand();
			for (int32 i = At * Rate; i < S.Num(); ++i)
			{
				const float T = (float)i / Rate - At, U = T / Long;
				if (U >= 1) { break; }
				P += (End + (Top - End) * FMath::Pow(1 - U, 1.3f)) * (1 + 0.012f * FMath::Sin(2 * PI * Wave * T)) / Rate;
				S[i] += FMath::Sin(2 * PI * P) * 0.11f * FMath::Min(1.f, T * 12) * FMath::Min(1.f, (1 - U) * 8) * (0.5f + 0.5f * U);
			}
		}
		FLow Hi, Lo;
		for (int32 i = 0; i < S.Num(); ++i) { const float T = (float)i / Rate, X = Noise(R); S[i] += (Hi.Run(X, 2600 - 700 * T) - Lo.Run(X, 700)) * 0.25f * FMath::Min(1.f, T * 1.5f); }
		FadeOut(S, 0.4f);
		return S;
	}

	/** レーザー：ビューーーンと鳴り続け（光が出ている1.6秒）、低くなりながら遠くへ響いて消える */
	TArray<float> MakeLaser(FRandomStream& R)
	{
		TArray<float> Dry = Silence(4.6f);
		constexpr float Hold = 1.6f;
		FLow Buzz, Hiss, Air, Hit; double A = 0, B = 0.3, C = 0.6; const float Tune = R.FRandRange(0.96f, 1.04f);
		for (int32 i = 0; i < Dry.Num(); ++i)
		{
			const float T = (float)i / Rate, After = FMath::Max(0.f, T - Hold);
			const float Hz = 104 * Tune * (1 - 0.5f * FMath::Exp(-T * 16)) * (1 + 0.05f * T) * (0.55f + 0.45f * FMath::Exp(-After * 1.2f));
			A += Hz / Rate; B += Hz * 1.007 / Rate; C += Hz * 1.498 / Rate;
			auto Saw = [](double P) { return (float)(2 * (P - FMath::FloorToDouble(P)) - 1); };
			const float Open = (520 + 2600 * FMath::Exp(-T * 5) + 900 * FMath::Min(1.f, T / Hold)) * FMath::Exp(-After * 1.1f) + 160; // 出だしが鋭く、消えるにつれてこもる
			const float Body = Buzz.Run(Saw(A) + Saw(B) + 0.5f * Saw(C), Open) * (1 + 0.12f * FMath::Sin(2 * PI * 9 * T));
			const float Ring = FMath::Sin(2 * PI * 8 * A + 1.5f * FMath::Sin(2 * PI * 5 * T)) * 0.10f + FMath::Sin(2 * PI * 12.02 * B) * 0.05f;
			const float X = Noise(R), Rush = (Air.Run(X, 3800) - Hiss.Run(X, 900)) * 0.55f;
			const float Punch = Hit.Run(Noise(R), 900) * 5 * FMath::Exp(-T * 9);
			const float Env = (1 - FMath::Exp(-T * 70)) * FMath::Exp(-After * 1.7f);
			Dry[i] = FMath::Tanh(1.3f * (Body * 0.75f + Ring + Rush + FMath::Sin(PI * A) * 0.8f + Punch)) * Env;
		}
		TArray<float> S = Dry;
		for (const FVector3f& E : { FVector3f(0.17f, 0.34f, 1600), FVector3f(0.39f, 0.26f, 1000), FVector3f(0.68f, 0.19f, 700), FVector3f(1.05f, 0.13f, 500) }) // ビルに跳ね返る余韻
		{
			FLow L; const int32 Late = E.X * Rate;
			for (int32 i = Late; i < S.Num(); ++i) { S[i] += L.Run(Dry[i - Late], E.Z) * E.Y; }
		}
		FadeOut(S, 1.2f);
		return S;
	}
}

void USmashSound::BeginPlay()
{
	Super::BeginPlay();
	const double T0 = FPlatformTime::Seconds();
	FRandomStream R(7);
	using FMaker = TArray<float> (*)(FRandomStream&);
	const FMaker Makers[] = { MakeLaunch, MakeBoom, MakeCrunch, MakeRumble, MakeThud, MakeGlass, MakeLaser, MakeFall, MakeOrbit, MakeMelt };
	for (int32 k = 0; k < (int32)ESmash::Num; ++k)
	{
		for (int32 n = 0; n < 3; ++n) { Pcm[k].Add(ToPcm(Makers[k](R))); }
	}
	// 音が重なって大きくなりすぎたら、割れる前に抑える
	USubmixEffectDynamicsProcessorPreset* Limit = NewObject<USubmixEffectDynamicsProcessorPreset>(this);
	FSubmixEffectDynamicsProcessorSettings Set;
	Set.DynamicsProcessorType = ESubmixEffectDynamicsProcessorType::Limiter;
	Set.PeakMode = ESubmixEffectDynamicsPeakMode::Peak;
	Set.ThresholdDb = -7; Set.Ratio = 20; Set.KneeBandwidthDb = 4; Set.LookAheadMsec = 10; Set.AttackTimeMsec = 1; Set.ReleaseTimeMsec = 160;
	Limit->SetSettings(Set);
	Limiter = Limit;
	UAudioMixerBlueprintLibrary::AddMasterSubmixEffect(this, Limit);
	UE_LOGF(LogTemp, Display, "SMASH sounds %.2fs", FPlatformTime::Seconds() - T0);
}

void USmashSound::Drop(int32 i)
{
	if (Playing[i]) { Playing[i]->Stop(); Playing[i]->DestroyComponent(); }
	Playing.RemoveAt(i); Voices.RemoveAt(i);
}

void USmashSound::Play(ESmash Kind, float Volume, float Cut)
{
	const int32 K = (int32)Kind;
	if (Volume < 0.02f || Pcm[K].Num() == 0) { return; }
	if (bTape) { Tape.Add({ Clock, Kind, Volume, Cut }); }
	// 同じ種類が多すぎるときは、一番小さく聞こえているものと入れ替える
	int32 Same = 0, Quiet = INDEX_NONE; float Least = 1e9f;
	for (int32 i = 0; i < Voices.Num(); ++i)
	{
		if (Voices[i].Kind != Kind) { continue; }
		++Same;
		const float Now = Voices[i].Volume * Voices[i].Left;
		if (Now < Least) { Least = Now; Quiet = i; }
	}
	Last[K] = (Last[K] + FMath::RandRange(1, 2)) % 3; // 同じ波形を続けて鳴らさない
	const TArray<int16>& Data = Pcm[K][Last[K]];
	const float Seconds = (float)Data.Num() / Rate;
	if (Same >= Mix[K].Max)
	{
		if (Least > Volume * Seconds) { return; }
		Drop(Quiet);
	}
	USoundWaveProcedural* W = NewObject<USoundWaveProcedural>(this);
	W->SetSampleRate(Rate);
	W->NumChannels = 1;
	W->Duration = Seconds;
	W->bLooping = false;
	W->QueueAudio((const uint8*)Data.GetData(), Data.Num() * sizeof(int16));
	const float Jitter = FMath::FRandRange(0.88f, 1.12f); // 毎回同じ音に聞こえないように少し変える
	if (UAudioComponent* C = UGameplayStatics::SpawnSound2D(this, W, Volume * Mix[K].Gain, Jitter * CurrentPitch, 0, nullptr, false, false))
	{
		if (Cut > 0) { C->SetLowPassFilterEnabled(true); C->SetLowPassFilterFrequency(Cut); }
		Playing.Add(C);
		Voices.Add({ Kind, Seconds, Jitter, Volume });
	}
}

/** 溶ける音は、低くするとこもって「ジュワーッ」に聞こえないので、スロー中もほとんど下げない */
static float Slowed(ESmash Kind, float Pitch) { return Kind == ESmash::Melt ? FMath::Max(Pitch, 0.88f) : Pitch; }

void USmashSound::Update(float RealDt, float Pitch)
{
	CurrentPitch = Pitch;
	for (int32 i = Playing.Num() - 1; i >= 0; --i)
	{
		FVoice& V = Voices[i];
		V.Left -= RealDt * V.Jitter * Slowed(V.Kind, Pitch);
		if (V.Left < -0.3f || !Playing[i]) { Drop(i); continue; }
		Playing[i]->SetPitchMultiplier(V.Jitter * Slowed(V.Kind, Pitch));
	}
}
