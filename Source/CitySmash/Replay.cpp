#include "Replay.h"
#include "City.h"
#include "Dust.h"
#include "ScoreBoard.h"
#include "SmashSound.h"
#include "Street.h"
#include "Tower.h"
#include "Algo/BinarySearch.h"
#include "Async/ParallelFor.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

static constexpr double Step = 0.05;                 // 記録する間隔（秒）。間は直線でつなぐ
static constexpr int64 MaxBytes = 600ll << 20;       // これを超えたら、それ以上は記録しない
static constexpr float BarWide = 900;

FReplay::FKey FReplay::FKey::Pack(int32 Bone, const FTransform3f& T)
{
	FKey K; K.Bone = (uint16)Bone;
	const FVector3f L = T.GetTranslation(), S = T.GetScale3D();
	FQuat4f R = T.GetRotation(); if (R.W < 0) { R = R * -1.f; }
	for (int32 i = 0; i < 3; ++i)
	{
		K.P[i] = (int16)FMath::Clamp(FMath::RoundToInt32(L[i]), -32767, 32767);
		K.Q[i] = (int16)FMath::RoundToInt32(FMath::Clamp(i == 0 ? R.X : i == 1 ? R.Y : R.Z, -1.f, 1.f) * 32767);
	}
	K.Sxy = (uint8)FMath::Clamp(FMath::RoundToInt32(S.X * 80), 0, 255); K.Sz = (uint8)FMath::Clamp(FMath::RoundToInt32(S.Z * 200), 0, 255);
	return K;
}

FTransform3f FReplay::FKey::Open() const
{
	const FVector3f V(Q[0] / 32767.f, Q[1] / 32767.f, Q[2] / 32767.f);
	return FTransform3f(FQuat4f(V.X, V.Y, V.Z, FMath::Sqrt(FMath::Max(0.f, 1 - V.SizeSquared()))).GetNormalized(), FVector3f(P[0], P[1], P[2]), FVector3f(Sxy / 80.f, Sxy / 80.f, Sz / 200.f));
}

bool FReplay::FKey::Differs(const FKey& O) const
{
	return P[0] != O.P[0] || P[1] != O.P[1] || P[2] != O.P[2] || Sxy != O.Sxy || Sz != O.Sz
		|| FMath::Abs(Q[0] - O.Q[0]) > 80 || FMath::Abs(Q[1] - O.Q[1]) > 80 || FMath::Abs(Q[2] - O.Q[2]) > 80;
}

void FReplay::Begin(UWorld* InWorld, FStreet& InStreet, FDust& InDust, USmashSound* InSound)
{
	World = InWorld; Street = &InStreet; Dust = &InDust; Sound = InSound;
	if (!GEngine || !GEngine->GameViewport) { return; }
	static const FSlateRoundedBoxBrush Plate(FLinearColor::White, 10.f), Thin(FLinearColor::White, 5.f);
	auto Text = [](TSharedPtr<STextBlock>& Out, int32 Size, const TCHAR* First)
	{
		return SAssignNew(Out, STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", Size)).ColorAndOpacity(FLinearColor::White).ShadowOffset(FVector2D(2, 2)).Justification(ETextJustify::Center).Text(FText::FromString(First));
	};
	TSharedPtr<STextBlock> Label;
	auto Key = [&](EDo Do, TSharedPtr<STextBlock>& Words, float Wide, const TCHAR* First)
	{
		return SNew(SBox).WidthOverride(Wide)[ SAssignNew(Button[(int32)Do - 1], SBorder).BorderImage(&Plate).Padding(FMargin(12, 9)).HAlign(HAlign_Center)[ Text(Words, 19, First) ] ];
	};
	GEngine->GameViewport->AddViewportWidgetContent(
		SAssignNew(Panel, SBox).Visibility(EVisibility::Collapsed)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().FillHeight(1).HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(FMargin(0, 22))[ Text(Title, 34, TEXT("")) ]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
			[
				SAssignNew(Button[(int32)EDo::Bar - 1], SBorder).BorderImage(&Thin).BorderBackgroundColor(FLinearColor(0.05f, 0.08f, 0.12f, 0.75f)).Padding(0)
				[
					SNew(SBox).WidthOverride(BarWide).HeightOverride(14).HAlign(HAlign_Left)
					[
						SAssignNew(Fill, SBox).WidthOverride(0)[ SNew(SBorder).BorderImage(&Thin).BorderBackgroundColor(FLinearColor(1, 0.55f, 0.1f)) ]
					]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(FMargin(0, 18, 0, 70))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0)[ Key(EDo::Again, Label, 190, TEXT("はじめから")) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0)[ Key(EDo::Pause, PauseText, 150, TEXT("止める")) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0)[ Key(EDo::Speed, SpeedText, 290, TEXT("")) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0)[ Key(EDo::Back, Label, 150, TEXT("戻る")) ]
			]
		]);
}

void FReplay::Clear()
{
	if (bOn) { Stop(); }
	Clock = NextMark = 0; Bytes = 0; FullAt = -1;
	Tracks.Reset(); TrackOf.Reset(); Props.Reset(); LiveProps.Reset(); Shots.Reset(); Marks.Reset(); Heli.Reset();
	if (Dust) { Dust->Tape.Reset(); }
	if (Street) { Street->Tape.Reset(); }
	if (Sound) { Sound->Tape.Reset(); }
}

void FReplay::AddProp(AActor* A)
{
	if (bOn || !A || FullAt >= 0) { return; }
	FProp P; P.Live = A;
	if (const UPointLightComponent* L = A->FindComponentByClass<UPointLightComponent>()) { P.Reach = L->AttenuationRadius; P.Color = L->GetLightColor(); }
	else if (const UStaticMeshComponent* C = A->FindComponentByClass<UStaticMeshComponent>())
	{
		P.Mesh.Reset(C->GetStaticMesh());
		if (UMaterialInstanceDynamic* M = Cast<UMaterialInstanceDynamic>(C->GetMaterial(0))) { P.Paint.Reset(M->Parent); P.Color = M->K2_GetVectorParameterValue(TEXT("Color")); }
	}
	else { return; }
	LiveProps.Add(Props.Add(MoveTemp(P)));
}

void FReplay::Record(double Dt, const TArray<TObjectPtr<ATower>>& Towers, int64 Score, const FVector& HeliPos, const FRotator& HeliRot, const FTank& Tank)
{
	Clock += Dt;
	Dust->Clock = Street->Clock = Sound->Clock = Clock;
	if (Clock >= NextMark)
	{
		NextMark = Clock + 0.1;
		if (Marks.Num() > 1 && Marks.Last().Score == Score && Marks[Marks.Num() - 2].Score == Score) { Marks.Last().T = Clock; } else { Marks.Add({ Clock, Score }); }
	}
	if (Heli.Num() == 0 || Clock - Heli.Last().T > Step) { Heli.Add({ Clock, HeliPos, HeliRot.Quaternion(), Tank }); }
	if (FullAt >= 0) { return; }

	for (int32 k = LiveProps.Num() - 1; k >= 0; --k)
	{
		FProp& P = Props[LiveProps[k]];
		const AActor* A = P.Live.Get();
		if (!A || A->IsActorBeingDestroyed()) { LiveProps.RemoveAtSwap(k); continue; }
		if (P.Path.Num() && Clock - P.Path.Last().T < 0.012) { continue; }
		FSample S{ Clock, A->GetActorLocation(), A->GetActorQuat(), A->GetActorScale3D(), 0, FLinearColor::Black };
		if (P.Reach > 0) { S.Power = A->FindComponentByClass<UPointLightComponent>()->Intensity; }
		else if (P.Paint) { UMaterialInstanceDynamic* M = Cast<UMaterialInstanceDynamic>(A->FindComponentByClass<UStaticMeshComponent>()->GetMaterial(0)); if (M) { S.Power = M->K2_GetScalarParameterValue(TEXT("Power")); S.Axis = M->K2_GetVectorParameterValue(TEXT("Axis")); } }
		P.Path.Add(S);
	}

	// 姿を見せている（＝一度でも壊れ始めた）ビルだけを、順番に少しずつ記録する
	struct FJob { FTrack* Track; const TArray<FTransform3f>* Pose; FFrame Frame; };
	TArray<int32> Due;
	for (ATower* X : Towers)
	{
		if (!X->IsReal()) { continue; }
		int32* Found = TrackOf.Find(X);
		if (!Found)
		{
			FTrack T; T.Real = X; T.Type.Reset(const_cast<UTowerType*>(&X->Kind())); T.At = X->GetActorLocation();
			T.Last.SetNumUninitialized(X->Kind().RestCS.Num());
			for (int32 b = 0; b < T.Last.Num(); ++b) { T.Last[b] = FKey::Pack(b, X->Kind().RestCS[b]); }
			Found = &TrackOf.Add(X, Tracks.Add(MoveTemp(T)));
			Tracks.Last().Next = Clock;
		}
		FTrack& T = Tracks[*Found];
		if (Clock < T.Next) { continue; }
		T.Next = FMath::Max(T.Next + Step, Clock + Step * 0.5);
		Due.Add(*Found);
	}
	if (Due.Num() == 0) { return; }
	TArray<FJob> Jobs;
	for (int32 i : Due)
	{
		FTrack& T = Tracks[i];
		FJob& J = Jobs.Add_GetRef({ &T, &T.Real->Poses(), {} });
		J.Frame.T = Clock; J.Frame.Lost = T.Real->LostMass(); T.Real->GetLook(J.Frame.Look);
	}
	ParallelFor(Jobs.Num(), [&](int32 i)
	{
		FJob& J = Jobs[i];
		FTrack& T = *J.Track;
		if (J.Pose->Num() != T.Last.Num()) { return; }
		const bool bMelting = J.Frame.Look[0] > 0;
		for (int32 b = 1 + T.Type->Elements.Num(); b < T.Last.Num(); ++b)
		{
			const FKey K = FKey::Pack(b, (*J.Pose)[b]);
			if (K.Differs(T.Last[b])) { T.Last[b] = K; J.Frame.Keys.Add(K); }
		}
		const bool bSame = T.Frames.Num() && !bMelting && J.Frame.Keys.Num() == 0 && J.Frame.Lost == T.Frames.Last().Lost && FMemory::Memcmp(J.Frame.Look, T.Frames.Last().Look, sizeof(J.Frame.Look)) == 0;
		if (bSame) { return; }
		if (T.Frames.Num() == 0 || J.Frame.T - T.Frames.Last().T > Step * 2.5)
		{
			// しばらく止まっていた後は、動き出す直前に「まだ止まっている」印を入れる。入れないと、止まっていた間もゆっくり動いて見える
			FFrame Still; Still.T = J.Frame.T - Step; Still.Lost = T.Frames.Num() ? T.Frames.Last().Lost : 0;
			FMemory::Memcpy(Still.Look, T.Frames.Num() ? T.Frames.Last().Look : J.Frame.Look, sizeof(Still.Look));
			T.Frames.Add(MoveTemp(Still));
		}
		J.Frame.Keys.Shrink();
		T.Frames.Add(MoveTemp(J.Frame));
	}, Jobs.Num() < 3);
	for (const FJob& J : Jobs) { if (J.Track->Frames.Num() && J.Track->Frames.Last().T == Clock) { Bytes += sizeof(FFrame) + J.Track->Frames.Last().Keys.GetAllocatedSize(); } }
	if (Bytes > MaxBytes) { FullAt = Clock; UE_LOGF(LogTemp, Display, "SMASH replay full at=%.1f", Clock); }
}

/** 点が一番多く入った10秒を探し、きっかけの1発から崩れ終わりまで広げる */
void FReplay::ChooseScene()
{
	const double End = FullAt >= 0 ? FullAt : Clock;
	auto ScoreAt = [&](double T) { const int32 i = Algo::UpperBoundBy(Marks, T, &FMark::T) - 1; return i < 0 ? (int64)0 : Marks[i].Score; };
	double Best = -1;
	for (const FMark& M : Marks) { if (M.T <= End) { const double G = ScoreAt(FMath::Min(End, M.T + 10)) - ScoreAt(M.T); if (G >= Best) { Best = G; T0 = M.T; } } }
	T1 = FMath::Min(End, T0 + 10);
	while (T1 - T0 > 4 && ScoreAt(T1 - 0.5) - ScoreAt(T0) > Best * 0.97) { T1 -= 0.5; } // 早く崩れ終わったら、短くする
	constexpr double Longest = 25;
	while (T1 < End && T1 - T0 < Longest - 6 && ScoreAt(T1 + 3) - ScoreAt(T1) > Best * 0.08) { T1 += 0.5; }
	while (T0 > 0 && T1 - T0 < Longest - 4 && ScoreAt(T0) - ScoreAt(T0 - 3) > Best * 0.08) { T0 -= 0.5; }
	// きっかけの1発が飛んでくる所から
	double Cue = T0 - 1.2;
	for (double S : Shots) { if (S <= T0 && S > T0 - 1) { Cue = S - 0.2; } }
	T0 = FMath::Max(0.0, FMath::Min(Cue, T0));
	T1 = FMath::Min(End, T1 + 2.5);
	Gain = ScoreAt(T1) - ScoreAt(T0);
}

AActor* FReplay::MakeCopy(const FProp& P) const
{
	if (P.Reach > 0)
	{
		AActor* A = World->SpawnActor<AActor>();
		UPointLightComponent* L = NewObject<UPointLightComponent>(A);
		A->SetRootComponent(L);
		L->SetMobility(EComponentMobility::Movable);
		L->bUseInverseSquaredFalloff = false;
		L->LightFalloffExponent = 3;
		L->SetIntensity(0); L->SetAttenuationRadius(P.Reach); L->SetLightColor(P.Color); L->SetCastShadows(false);
		L->RegisterComponent();
		return A;
	}
	AStaticMeshActor* A = World->SpawnActor<AStaticMeshActor>();
	UStaticMeshComponent* C = A->GetStaticMeshComponent();
	C->SetMobility(EComponentMobility::Movable);
	C->SetStaticMesh(P.Mesh.Get());
	C->SetCollisionProfileName(TEXT("NoCollision"));
	if (P.Paint)
	{
		UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(P.Paint.Get(), A);
		M->SetVectorParameterValue(TEXT("Color"), P.Color);
		M->SetScalarParameterValue(TEXT("Power"), 0);
		C->SetMaterial(0, M);
		C->SetCastShadow(false);
	}
	return A;
}

void FReplay::Start(const TArray<TObjectPtr<ATower>>& Towers, const FTuning& Tuning)
{
	if (bOn || !HasScene()) { return; }
	const double Began = FPlatformTime::Seconds();
	ChooseScene();
	bOn = true; bPaused = false; Speed = 0; Hold = 0;
	int32 Ghosts = 0;
	for (FTrack& T : Tracks)
	{
		ATower* X = T.Real.Get();
		if (!X) { continue; }
		T.State = T.Type->RestCS; T.Cur = -1; T.bShown = false; T.bDirty = true;
		X->Conceal(true);
		if (T.Frames.Num() == 0 || T.Frames[0].T > T1) { continue; } // この場面では、まだ壊れていない
		ATower* G = World->SpawnActor<ATower>(T.At, FRotator::ZeroRotator);
		G->Build(T.Type.Get(), Tuning);
		G->BeGhost();
		T.Ghost = G;
		++Ghosts;
	}
	for (int32 i : LiveProps) { if (AActor* A = Props[i].Live.Get()) { A->SetActorHiddenInGame(true); } }
	// 場面の始まりの姿を覚えておき、巻き戻しに使う
	Time = T0;
	for (FTrack& T : Tracks) { T.SnapCur = -1; }
	Seek(T0);
	for (FTrack& T : Tracks) { T.Snap = T.State; T.SnapCur = T.Cur; }
	int32 Copies = 0;
	for (FProp& P : Props)
	{
		if (P.Path.Num() < 2 || P.Path.Last().T < T0 || P.Path[0].T > T1) { continue; }
		P.Copy = MakeCopy(P); P.Copy->SetActorHiddenInGame(true); ++Copies;
	}
	Dust->Stash(); Street->Stash(); Sound->bTape = false;
	Seek(T0);
	Title->SetText(FText::FromString(TEXT("一番大きく崩れた場面　　+") + FText::AsNumber(Gain).ToString() + TEXT(" 点")));
	if (Panel) { Panel->SetVisibility(EVisibility::HitTestInvisible); }
	UE_LOGF(LogTemp, Display, "SMASH replay start from=%.1f to=%.1f of=%.1f gain=%lld ghosts=%d props=%d puffs=%d memory=%lldMB took=%.2fs", T0, T1, Clock, Gain, Ghosts, Copies, Dust->Tape.Num(), Bytes >> 20, FPlatformTime::Seconds() - Began);
}

void FReplay::Stop()
{
	if (!bOn) { return; }
	bOn = false;
	for (FTrack& T : Tracks)
	{
		if (T.Ghost.IsValid()) { T.Ghost->Destroy(); }
		if (T.Real.IsValid()) { T.Real->Conceal(false); }
		T.Ghost.Reset(); T.State.Empty(); T.Snap.Empty(); T.Out.Empty();
	}
	for (FProp& P : Props) { if (P.Copy.IsValid()) { P.Copy->Destroy(); } P.Copy.Reset(); }
	for (int32 i : LiveProps) { if (AActor* A = Props[i].Live.Get()) { A->SetActorHiddenInGame(false); } }
	Dust->Unstash(); Street->Unstash(); Sound->bTape = true;
	for (ATower* X : ATower::All) { if (!X->IsReal()) { X->ShowShell(true); } }
	Cut.Reset();
	if (Panel) { Panel->SetVisibility(EVisibility::Collapsed); }
	UE_LOGF(LogTemp, Display, "SMASH replay stop at=%.1f", Time);
}

/** 記録をTまで順に当てはめる（前へ進むだけ） */
void FReplay::Advance(double T)
{
	ParallelFor(Tracks.Num(), [&](int32 i)
	{
		FTrack& K = Tracks[i];
		if (!K.State.Num()) { return; }
		while (K.Cur + 1 < K.Frames.Num() && K.Frames[K.Cur + 1].T <= T)
		{
			++K.Cur; K.bDirty = true;
			for (const FKey& Y : K.Frames[K.Cur].Keys) { K.State[Y.Bone] = Y.Open(); }
		}
	});
	Time = T;
}

void FReplay::Seek(double T)
{
	for (FTrack& K : Tracks)
	{
		if (!K.State.Num()) { continue; }
		if (K.SnapCur >= 0 && K.Snap.Num()) { K.State = K.Snap; K.Cur = K.SnapCur; } else { K.State = K.Type->RestCS; K.Cur = -1; }
		K.bDirty = true;
	}
	Time = -1;
	Advance(T);
	Dust->ShowTape(T);
}

void FReplay::ShowTracks()
{
	TArray<FTrack*> Move;
	for (FTrack& K : Tracks)
	{
		ATower* X = K.Real.Get(); ATower* G = K.Ghost.Get();
		if (!X) { continue; }
		// 壊れ始めるまでは、街のほかのビルと同じ「外側だけの形」で見せる
		const bool bShow = G && K.Cur >= 0;
		X->ShowShell(!bShow && !Cut.Contains(X));
		if (G && (bShow != K.bShown || K.bDirty)) { G->SetActorHiddenInGame(!bShow); }
		K.bShown = bShow;
		if (bShow && (K.bDirty || (K.Cur + 1 < K.Frames.Num() && K.Frames[K.Cur + 1].Keys.Num()))) { Move.Add(&K); }
	}
	ParallelFor(Move.Num(), [&](int32 i)
	{
		FTrack& K = *Move[i];
		K.Out.SetNumUninitialized(K.State.Num());
		for (int32 b = 0; b < K.State.Num(); ++b) { K.Out[b] = FTransform(K.State[b]); }
		if (K.Cur + 1 >= K.Frames.Num()) { return; }
		const FFrame& A = K.Frames[K.Cur]; const FFrame& B = K.Frames[K.Cur + 1];
		const float F = FMath::Clamp((Time - A.T) / FMath::Max(1e-4, B.T - A.T), 0.0, 1.0);
		for (const FKey& Y : B.Keys) { FTransform3f M; M.Blend(K.State[Y.Bone], Y.Open(), F); K.Out[Y.Bone] = FTransform(M); }
	});
	for (FTrack* K : Move) { K->Ghost->SetGhostPose(MoveTemp(K->Out)); K->bDirty = false; }
	for (FTrack& K : Tracks)
	{
		if (!K.bShown) { continue; }
		const FFrame& A = K.Frames[K.Cur]; const FFrame& B = K.Frames[FMath::Min(K.Cur + 1, K.Frames.Num() - 1)];
		const float F = FMath::Clamp((Time - A.T) / FMath::Max(1e-4, B.T - A.T), 0.0, 1.0);
		float Look[8]; for (int32 k = 0; k < 8; ++k) { Look[k] = FMath::Lerp(A.Look[k], B.Look[k], F); }
		K.Ghost->SetLook(Look);
	}
}

void FReplay::ShowProps()
{
	for (FProp& P : Props)
	{
		AActor* A = P.Copy.Get();
		if (!A) { continue; }
		const int32 i = Algo::UpperBoundBy(P.Path, Time, &FSample::T) - 1;
		const bool bShow = i >= 0 && i + 1 < P.Path.Num();
		A->SetActorHiddenInGame(!bShow);
		if (!bShow) { continue; }
		const FSample& U = P.Path[i]; const FSample& V = P.Path[i + 1];
		const double F = (Time - U.T) / FMath::Max(1e-4, V.T - U.T);
		A->SetActorTransform(FTransform(FQuat::Slerp(U.Q, V.Q, F), FMath::Lerp(U.P, V.P, F), FMath::Lerp(U.S, V.S, F)));
		const float Power = FMath::Lerp(U.Power, V.Power, F);
		if (P.Reach > 0) { A->FindComponentByClass<UPointLightComponent>()->SetIntensity(Power); }
		else if (P.Paint)
		{
			UMaterialInstanceDynamic* M = Cast<UMaterialInstanceDynamic>(A->FindComponentByClass<UStaticMeshComponent>()->GetMaterial(0));
			M->SetScalarParameterValue(TEXT("Power"), Power); M->SetVectorParameterValue(TEXT("Axis"), V.Axis);
		}
	}
}

void FReplay::CutAway(const FVector& Eye, const FVector& Aim)
{
	TSet<const ATower*> Actors; // この場面で崩れるビルは消さない
	TArray<FVector, TInlineAllocator<2>> See = { Aim }; // 画面の真ん中と、転がっていく目玉の建物
	for (const FTrack& K : Tracks)
	{
		if (!K.Ghost.IsValid()) { continue; }
		Actors.Add(K.Real.Get());
		if (!K.Type->IsMark()) { continue; }
		FVector3d Mid = FVector::ZeroVector; int32 Num = 0;
		for (int32 b = 1 + K.Type->Elements.Num(); b < K.State.Num(); ++b) { const FVector P(K.State[b].GetTranslation()); if (P.Z > -200) { Mid += P; ++Num; } }
		if (Num > 100) { See.Add(K.At + Mid / Num); }
	}
	for (ATower* X : ATower::All)
	{
		const FVector2D H = X->HalfAt(500); const FVector O = X->GetActorLocation();
		// 境目で点いたり消えたりしないように、消した後は少し広く見る
		const FBox B = FBox(O - FVector(H, 0), O + FVector(H, X->Height() + 300)).ExpandBy(Cut.Contains(X) ? FVector(900, 900, 500) : FVector(350, 350, 0));
		const bool bCut = B.IsInside(Eye) || (!Actors.Contains(X) && !B.IsInside(Aim) && See.ContainsByPredicate([&](const FVector& P) { return FMath::LineBoxIntersection(B, Eye, P, P - Eye); }));
		if (bCut) { Cut.Add(X); } else { Cut.Remove(X); }
		if (!X->IsReal()) { X->ShowShell(!bCut); } // 壊れたことのあるビルは ShowTracks で
	}
}

void FReplay::Play(float Real, const FVector& Eye, const FVector& Aim, const FRotator& View, EDo Hover)
{
	const double Was = Time;
	float Dt = bPaused ? 0 : Real * Rate();
	if (Time + Dt >= T1)
	{
		Dt = FMath::Max(0.0, T1 - Time);
		if (!bPaused && (Hold += Real) > 1.6f) { Hold = 0; Seek(T0); Dt = 0; }
	}
	if (Dt > 0)
	{
		Advance(Time + Dt);
		Dust->AddTape(Was, Time);
		for (const USmashSound::FNote& N : Sound->Tape) { if (N.T > Was && N.T <= Time) { Sound->Play(N.Kind, N.Volume, N.Cut); } }
	}
	CutAway(Eye, Aim);
	ShowTracks();
	ShowProps();
	Street->ShowTape(Time);
	Dust->Tick(Dt, Eye, View);
	if (!Panel) { return; }
	Fill->SetWidthOverride(BarWide * FMath::Clamp((Time - T0) / FMath::Max(0.1, T1 - T0), 0.0, 1.0));
	PauseText->SetText(FText::FromString(bPaused ? TEXT("動かす") : TEXT("止める")));
	static const TCHAR* Names[] = { TEXT("速さ：ゆっくり"), TEXT("速さ：ふつう"), TEXT("速さ：とてもゆっくり") };
	SpeedText->SetText(FText::FromString(Names[Speed]));
	for (int32 k = 0; k < 4; ++k) { Button[k]->SetBorderBackgroundColor((int32)Hover == k + 1 ? FLinearColor(1, 0.55f, 0.1f, 0.95f) : FLinearColor(0.05f, 0.08f, 0.12f, 0.8f)); }
}

FReplay::EDo FReplay::Under(const FVector2D& Pixel, const FVector2D& Screen, float& Frac) const
{
	if (!bOn || !Panel) { return EDo::None; }
	for (int32 k = 0; k < 5; ++k)
	{
		FVector2D F;
		if (FScoreBoard::Over(Button[k], Pixel, Screen, k == 4 ? 16 : 7, &F)) { Frac = F.X; return (EDo)(k + 1); }
	}
	return EDo::None;
}

float FReplay::BarAt(const FVector2D& Pixel, const FVector2D& Screen) const
{
	FVector2D F(0, 0);
	FScoreBoard::Over(Button[4], Pixel, Screen, 0, &F);
	return F.X;
}

FVector FReplay::PickAt(const TArray<TObjectPtr<ATower>>& Towers, const FVector& From, const FVector& Dir) const
{
	double Best = 60000;
	for (double D = 0; D < Best; D += 60) { const FVector P = From + Dir * D; if (P.Z < City::Surface(P.Y)) { Best = D; break; } }
	TSet<const ATower*> Broken;
	for (const FTrack& K : Tracks)
	{
		if (!K.bShown) { continue; }
		Broken.Add(K.Real.Get());
		for (int32 b = 1 + K.Type->Elements.Num(); b < K.State.Num(); ++b)
		{
			const FVector To = K.At + FVector(K.State[b].GetTranslation()) - From;
			const double D = To | Dir;
			if (D > 0 && D < Best && (To - Dir * D).SizeSquared() < FMath::Square(260.0)) { Best = D; }
		}
	}
	for (const ATower* X : Towers)
	{
		if (Broken.Contains(X) || Cut.Contains(X)) { continue; }
		const FVector2D H = X->HalfAt(500); const FVector O = X->GetActorLocation(), Far = Dir * Best;
		FVector Hit, Normal; float T;
		if (FMath::LineExtentBoxIntersection(FBox(O - FVector(H, 0), O + FVector(H, X->Height())), From, From + Far, FVector::ZeroVector, Hit, Normal, T)) { Best *= T; }
	}
	return From + Dir * Best;
}

void FReplay::Press(EDo Do, float Frac)
{
	if (Do == EDo::Again) { Hold = 0; bPaused = false; Seek(T0); }
	else if (Do == EDo::Pause) { if (bPaused && Time >= T1) { Seek(T0); } bPaused = !bPaused; }
	else if (Do == EDo::Speed) { Speed = (Speed + 1) % 3; }
	else if (Do == EDo::Bar) { Hold = 0; const double T = FMath::Lerp(T0, T1, (double)FMath::Clamp(Frac, 0.f, 1.f)); if (FMath::Abs(T - Time) > 0.02) { Seek(T); } }
}

void FReplay::HeliAt(FVector& Pos, FRotator& Rot, FTank& Tank) const
{
	const int32 i = Algo::UpperBoundBy(Heli, Time, &FHeli::T) - 1;
	if (i < 0) { return; }
	const FHeli& A = Heli[i]; const FHeli& B = Heli[FMath::Min(i + 1, Heli.Num() - 1)];
	const double F = FMath::Clamp((Time - A.T) / FMath::Max(1e-4, B.T - A.T), 0.0, 1.0);
	Pos = FMath::Lerp(A.P, B.P, F); Rot = FQuat::Slerp(A.Q, B.Q, F).Rotator();
	Tank = A.Tank;
	if (A.Tank.bOn && B.Tank.bOn) { Tank.P = FMath::Lerp(A.Tank.P, B.Tank.P, F); Tank.Hull = FQuat::Slerp(A.Tank.Hull, B.Tank.Hull, F); Tank.Size = FMath::Lerp(A.Tank.Size, B.Tank.Size, (float)F); }
}

void FReplay::BestView(const TArray<TObjectPtr<ATower>>& Towers, FVector& Center, float& Dist, float& Yaw, float& Pitch) const
{
	// 見たい所：この場面で動いた部材の、ビルごと・半秒ごとの真ん中。転がる物の通り道も入る
	struct FSpot { FVector P; double W, T; };
	TArray<FSpot> Spots; double Sum = 0; Center = FVector::ZeroVector;
	TSet<const ATower*> Broken;
	for (const FTrack& K : Tracks)
	{
		if (K.Frames.Num() && K.Frames[0].T < T1) { Broken.Add(K.Real.Get()); }
		double Next = T0;
		for (int32 i = Algo::LowerBoundBy(K.Frames, T0, &FFrame::T); i < K.Frames.Num() && K.Frames[i].T <= T1; ++i)
		{
			const FFrame& F = K.Frames[i];
			if (F.T < Next || F.Keys.Num() < 20) { continue; }
			Next = F.T + 0.5;
			FVector Mid = FVector::ZeroVector; int32 Num = 0; double Top = 0;
			for (const FKey& Y : F.Keys) { if (Y.P[2] > -5000) { Mid += FVector(Y.P[0], Y.P[1], Y.P[2]); Top = FMath::Max(Top, (double)Y.P[2]); ++Num; } }
			if (Num < 20) { continue; }
			const double W = FMath::Sqrt((double)Num) * (K.Type->IsMark() ? 3 : 1); // 目玉の建物を優先する
			Mid /= Num;
			Spots.Add({ K.At + Mid, W, F.T }); Spots.Add({ K.At + FVector(Mid.X, Mid.Y, Top), W * 0.4, F.T }); // 真ん中と、てっぺん
			Center += (K.At + Mid) * W; Sum += W;
		}
	}
	if (Sum <= 0) { return; }
	Center /= Sum;
	double Var = 0; for (const FSpot& S : Spots) { Var += FVector::DistSquared2D(S.P, Center) * S.W / Sum / 1.4; }
	const double Base = FMath::Clamp(FMath::Sqrt(Var) * 2.6 + 10000, 12000.0, 32000.0);

	// 見たい所が、画面に入って、その時に立っているビルに隠れない向きと遠さを選ぶ。同じくらいなら、撃ったときの向きに近く、低く、近いほう
	struct FWall { FBox Box; double Until; bool bActor; };
	TArray<FWall> Walls;
	for (const ATower* X : Towers)
	{
		double Until = 1e9;
		for (const FTrack& K : Tracks) { if (K.Real == X && K.Frames.Num()) { Until = K.Frames[0].T + 2; } }
		if (Until < T0) { continue; }
		const FVector2D H = X->HalfAt(500); const FVector O = X->GetActorLocation();
		Walls.Add({ FBox(O - FVector(H, 0), O + FVector(H, X->Height())), Until, Until < T1 + 2 });
	}
	Center.Z -= Base * 0.05; // 下のボタンに隠れないように、少し上に映す
	FVector P = FVector::ZeroVector; FRotator Seen = FRotator::ZeroRotator; FTank K0; HeliAt(P, Seen, K0);
	struct FTry { double Cost, Hidden, Out, Far; float Turn, Down; };
	TArray<FTry> Tries;
	for (float Far : { 1.f, 1.3f, 1.65f }) if (Base * Far < 45000) for (float Down : { -26.f, -34.f, -43.f, -54.f }) for (int32 k = 0; k < 24; ++k) { Tries.Add({ 0, 0, 0, Base * Far, (k % 2 ? 1 : -1) * ((k + 1) / 2) * 15.f, Down }); }
	const float Every = FMath::Max(1.f, Spots.Num() / 120.f); // 多いときは間引く
	ParallelFor(Tries.Num(), [&](int32 i)
	{
		FTry& Y = Tries[i];
		const FRotator R(Y.Down, Seen.Yaw + Y.Turn, 0);
		const FVector Eye = Center - R.Vector() * Y.Far;
		double All = 0;
		TArray<const FWall*> Left; int32 Gone = 0; // 間に立つビルは消えるので、無いものとして見る。ただし、消える数は少ないほうがいい
		for (const FWall& W : Walls) { if (!W.bActor && FMath::LineBoxIntersection(W.Box.ExpandBy(FVector(350, 350, 0)), Eye, Center, Center - Eye)) { ++Gone; } else { Left.Add(&W); } }
		for (float n = 0; n < Spots.Num(); n += Every)
		{
			const FSpot& S = Spots[(int32)n];
			All += S.W;
			const FVector V = R.UnrotateVector(S.P - Eye);
			if (V.X < 1 || FMath::Abs(V.Y / V.X) > 0.45 || V.Z / V.X > 0.25 || V.Z / V.X < -0.19) { Y.Out += S.W; }
			for (const FWall* W : Left) { if (W->Until > S.T && (W->Box.IsInside(Eye) || FMath::LineBoxIntersection(W->Box, Eye, S.P, S.P - Eye))) { Y.Hidden += S.W; break; } }
		}
		Y.Hidden /= All; Y.Out /= All;
		Y.Cost = Y.Hidden + Y.Out * 1.4 + Gone * 0.05 + FMath::Abs(Y.Turn) / 1500 + (-26 - Y.Down) / 200 + (Y.Far / Base - 1) * 0.12;
	});
	const FTry* Best = &Tries[0];
	for (const FTry& Y : Tries) { if (Y.Cost < Best->Cost) { Best = &Y; } }
	Yaw = FRotator::NormalizeAxis(Seen.Yaw + Best->Turn); Pitch = Best->Down; Dist = Best->Far;
	UE_LOGF(LogTemp, Display, "SMASH replay view center=(%.0f,%.0f,%.0f) dist=%.0f turn=%.0f pitch=%.0f hidden=%.0f%% out=%.0f%% spots=%d", Center.X, Center.Y, Center.Z, Dist, Best->Turn, Pitch, Best->Hidden * 100, Best->Out * 100, Spots.Num());
}
