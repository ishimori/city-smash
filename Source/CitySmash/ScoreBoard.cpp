#include "ScoreBoard.h"
#include "Tower.h"
#include "Layout.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Misc/FileHelper.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SViewport.h"
#include "Widgets/Text/STextBlock.h"

static const FLinearColor White(1, 1, 1), Orange(1, 0.55f, 0.1f), Pale(0.75f, 0.80f, 0.85f);
const FScoreBoard::FArm FScoreBoard::Arm[] = { { TEXT("ミサイル"), 0, MaxAmmo }, { TEXT("レーザー"), 600000, 3 }, { TEXT("クラスター爆弾"), 1500000, 2 }, { TEXT("衛星からの一撃"), 3000000, 1 } };
static FText Num(int64 N, const TCHAR* Unit) { return FText::FromString(FText::AsNumber(N).ToString() + Unit); }

void FScoreBoard::Begin(const FString& InSaveFile, const FString& InOldFile, bool bInChallenge)
{
	SaveFile = InSaveFile;
	bChallenge = bInChallenge;
	FString S;
	if (!InOldFile.IsEmpty() && FFileHelper::LoadFileToString(S, *InOldFile))
	{
		// 合計は引き継ぐ。手に入れた武器を失わないように
		TArray<FString> P; S.ParseIntoArrayWS(P);
		if (P.Num() >= 2) { OldBest = FCString::Atoi64(*P[0]); Total = FCString::Atoi64(*P[1]); }
	}
	if (!SaveFile.IsEmpty() && FFileHelper::LoadFileToString(S, *SaveFile))
	{
		TArray<FString> P; S.ParseIntoArrayWS(P);
		if (P.Num() >= 2) { Best = FCString::Atoi64(*P[0]); Total = FCString::Atoi64(*P[1]); }
		for (int32 i = 0; i < Kinds && P.IsValidIndex(i + 2); ++i) { Bests[i] = FCString::Atoi64(*P[i + 2]); } // 種類ごとのベストが無い、前の版の記録も読める
	}
	if (!GEngine || !GEngine->GameViewport) { return; }
	static const FSlateRoundedBoxBrush Plate(FLinearColor::White, 10.f);
	auto Text = [](TSharedPtr<STextBlock>& Out, const TCHAR* Face, int32 Size, const FLinearColor& Color, const TCHAR* First = TEXT(""))
	{
		return SAssignNew(Out, STextBlock).Font(FCoreStyle::GetDefaultFontStyle(Face, Size)).ColorAndOpacity(Color).ShadowOffset(FVector2D(2, 2)).Justification(ETextJustify::Center).Text(FText::FromString(First));
	};
	// 押したかどうかは、ゲームの側でカーソルの位置から調べる（下の Under）
	auto Button = [&](TSharedPtr<SBorder>& Out, TSharedPtr<STextBlock>& Words, int32 Size, const TCHAR* First)
	{
		return SAssignNew(Out, SBorder).BorderImage(&Plate).Padding(FMargin(20, 9)).HAlign(HAlign_Center)[ Text(Words, TEXT("Bold"), Size, White, First) ];
	};
	TSharedPtr<STextBlock> Label;
	const TSharedRef<SVerticalBox> Rack = SNew(SVerticalBox);
	for (int32 i = 0; i < Arms; ++i) { Rack->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(FMargin(0, i ? 14 : 12, 0, 0))[ Button(ArmButton[i], ArmText[i], 18, Arm[i].Name) ]; }
	UGameViewportClient* View = GEngine->GameViewport;
	View->AddViewportWidgetContent(
		SAssignNew(Roots[0], SBox).HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(FMargin(0, 16)).Visibility(EVisibility::HitTestInvisible)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[ Text(ScoreText, TEXT("Bold"), 40, White) ]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[ Text(GainText, TEXT("Bold"), 26, Orange) ]
		]);
	View->AddViewportWidgetContent(
		SAssignNew(Roots[1], SBox).HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(FMargin(28, 20)).Visibility(EVisibility::HitTestInvisible)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[ Text(AmmoText, TEXT("Bold"), 30, White) ]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[ Text(BestText, TEXT("Regular"), 17, Pale) ]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[ Rack ]
		]);
	View->AddViewportWidgetContent(
		SAssignNew(Roots[2], SBox).HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(28, 24)).Visibility(EVisibility::HitTestInvisible)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)[ Button(SwitchButton, SwitchText, 16, TEXT("")) ]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(FMargin(0, 30, 0, 0))[ Button(RideButton, RideText, 16, TEXT("")) ]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(FMargin(0, 30, 0, 0))[ Button(CityButton, Label, 16, TEXT("ちがう街にする")) ]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(FMargin(0, 30, 0, 0))[ Button(PeekButton, Label, 16, TEXT("崩れる場面を見る")) ]
		]);
	View->AddViewportWidgetContent(
		SAssignNew(Panel, SBox).HAlign(HAlign_Center).VAlign(VAlign_Center).Visibility(EVisibility::Collapsed)
		[
			SNew(SBorder).BorderImage(&Plate).BorderBackgroundColor(FLinearColor(0.01f, 0.02f, 0.04f, 0.82f)).Padding(FMargin(56, 30))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[ Text(ResultText, TEXT("Bold"), 54, White) ]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(FMargin(0, 10, 0, 24))[ Text(NoteText, TEXT("Regular"), 20, Pale) ]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(FMargin(0, 0, 0, 30))[ Button(WatchButton, Label, 22, TEXT("▶  崩れる場面を見る")) ]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0)[ Button(AgainButton, Label, 22, TEXT("新しい街でもう1回")) ]
					+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0)[ Button(RetryButton, Label, 22, TEXT("同じ街でもう1回")) ]
					+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0)[ Button(FreeButton, Label, 22, TEXT("撃ち放題で続ける")) ]
				]
			]
		]);
}

void FScoreBoard::Reset(int32 InKind)
{
	static_assert(Kinds == FLayout::Themes);
	Kind = InKind;
	bDone = false;
	Weapon = EWeapon::Missile;
	for (int32 i = 0; i < Arms; ++i) { Left[i] = Arm[i].Max; }
	Ammo = MaxAmmo; Down = 0; Score = 0;
	Shown = Gain = 0; Timer = Quiet = Waited = DoneAge = 0; GainAge = 9;
	Show();
}

void FScoreBoard::SetChallenge(bool bOn)
{
	bChallenge = bOn;
	bDone = false;
	if (!Can(Weapon)) { Weapon = EWeapon::Missile; }
	Show();
}

void FScoreBoard::Pick(EWeapon W) { if (Can(W)) { Weapon = W; } }

bool FScoreBoard::Ram()
{
	if (bChallenge && (Ammo <= 0 || bDone)) { return false; }
	Ammo -= bChallenge;
	Gain = 0;
	return true;
}

bool FScoreBoard::Spend(EWeapon& Out)
{
	if (bChallenge && Ammo <= 0) { return false; }
	Out = Weapon;
	if (bChallenge)
	{
		--Ammo;
		if (--Left[(int32)Weapon] <= 0) { Weapon = EWeapon::Missile; }
	}
	Gain = 0; // 「+N」は、最後に撃ってから増えた分
	return true;
}

void FScoreBoard::Conceal(bool bOn)
{
	DoneAge = 0; // 戻った勢いで、別のボタンを押してしまわないように
	for (TSharedPtr<SWidget>& R : Roots) { if (R) { R->SetVisibility(bOn ? EVisibility::Collapsed : EVisibility::HitTestInvisible); } }
	if (bOn && Panel) { Panel->SetVisibility(EVisibility::Collapsed); } else { Show(); }
}

bool FScoreBoard::Over(const TSharedPtr<SBorder>& B, const FVector2D& Pixel, const FVector2D& Screen, double Wider, FVector2D* Frac)
{
	const TSharedPtr<SViewport> View = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetGameViewportWidget() : nullptr;
	if (!View || !B || Screen.X < 1 || Screen.Y < 1) { return false; }
	const FGeometry& G = View->GetCachedGeometry(); const FGeometry& R = B->GetCachedGeometry();
	const FVector2D At(G.LocalToAbsolute(Pixel / Screen * FVector2D(G.GetLocalSize()))), P(R.GetAbsolutePosition()), Size(R.GetAbsoluteSize());
	if (Size.X < 1 || Size.Y < 1) { return false; }
	if (Frac) { *Frac = (At - P) / Size; }
	return FBox2D(P, P + Size).ExpandBy(Wider * G.GetAbsoluteSize().X / FMath::Max(1.0, (double)G.GetLocalSize().X)).IsInside(At);
}

FScoreBoard::EDo FScoreBoard::Under(const FVector2D& Pixel, const FVector2D& Screen) const
{
	if (!SwitchButton) { return EDo::None; }
	auto In = [&](const TSharedPtr<SBorder>& B) { return Over(B, Pixel, Screen, 14); }; // 少し外れただけで弾を無駄に撃たないように、見た目よりひとまわり広く受け付ける
	if (bDone)
	{
		if (DoneAge < 0.8f) { return EDo::None; } // 撃っている勢いで、出たばかりのボタンを押してしまわないように
		if (CanWatch() && In(WatchButton)) { return EDo::Watch; }
		return In(AgainButton) ? EDo::Challenge : In(RetryButton) ? EDo::Retry : In(FreeButton) ? EDo::Free : EDo::None;
	}
	for (int32 i = 0; i < Arms; ++i) { if (In(ArmButton[i])) { return (EDo)((int32)EDo::Arm + i); } }
	if (In(RideButton)) { return EDo::Ride; }
	if (CanMove() && In(CityButton)) { return EDo::NewCity; }
	if (CanWatch() && In(PeekButton)) { return EDo::Watch; }
	return In(SwitchButton) ? (bChallenge ? EDo::Free : EDo::Challenge) : EDo::None;
}

void FScoreBoard::Tick(float Dt, float Real, const TArray<TObjectPtr<ATower>>& Towers, int32 InAir, EDo Hover)
{
	Timer += Real; GainAge += Real; DoneAge += Real;
	if (!bDone && Timer > 0.1f)
	{
		Timer = 0;
		double Lost = 0; Down = 0; Full = 0;
		for (const ATower* T : Towers) { Lost += T->LostMass(); Full += FMath::RoundToInt64(T->FullMass() / 1000); Down += T->LostMass() > T->FullMass() * 0.5; }
		const int64 Now = FMath::RoundToInt64(Lost / 1000 * (Full > 0 ? Perfect / Full : 1)); // 低い街でも高い街でも、全部崩せば同じ点になる
		if (Now > Score)
		{
			if (GainAge > 1.6f) { Gain = 0; }
			Gain += Now - Score; GainAge = 0; Quiet = 0;
			Score = Now;
		}
	}
	if (bChallenge && !bDone && Ammo == 0 && InAir == 0)
	{
		// 崩れが収まるまで待ってから結果を出す
		bool bMoving = false;
		for (const ATower* T : Towers) { bMoving |= T->IsMoving(); }
		Quiet += Dt; // 点数が増えると0に戻る
		Waited += Dt;
		if (Quiet > (bMoving ? 4 : 1.5f) || Waited > 25) { Finish(); }
	}
	Shown = FMath::Abs(Score - Shown) < 1 ? Score : FMath::Lerp(Shown, (double)Score, 1 - FMath::Exp(-9.0 * Real));
	if (!SwitchButton) { return; }
	Show();
	auto Paint = [&](TSharedPtr<SBorder>& B, bool bOn, bool bMain) { B->SetBorderBackgroundColor(bOn ? FLinearColor(1, 0.55f, 0.1f, 0.95f) : bMain ? FLinearColor(0.75f, 0.28f, 0.02f, 0.95f) : FLinearColor(0.05f, 0.08f, 0.12f, 0.7f)); };
	Paint(SwitchButton, !bDone && (Hover == EDo::Challenge || Hover == EDo::Free), false);
	for (int32 i = 0; i < Arms; ++i) { Paint(ArmButton[i], (int32)Hover == (int32)EDo::Arm + i && Can((EWeapon)i), (int32)Weapon == i); }
	Paint(AgainButton, bDone && Hover == EDo::Challenge, true);
	Paint(RideButton, Hover == EDo::Ride, false);
	Paint(CityButton, Hover == EDo::NewCity, false);
	Paint(WatchButton, Hover == EDo::Watch, false); Paint(PeekButton, Hover == EDo::Watch, false);
	Paint(RetryButton, bDone && Hover == EDo::Retry, false);
	Paint(FreeButton, bDone && Hover == EDo::Free, false);
}

void FScoreBoard::Finish()
{
	bDone = true; DoneAge = 0; Shown = Score;
	const int64 Old = CityBest(), OldAll = Best;
	const bool bNew = Score > Old, bNewAll = Kind >= 0 && Score > OldAll;
	CityBest() = FMath::Max(Old, Score);
	Best = FMath::Max(Best, Score);
	const int64 Was = Total;
	Total += Score;
	FString Got, Goal; // 今回手に入った武器と、次に手に入る武器
	for (const FArm& A : Arm)
	{
		if (Was < A.At && Total >= A.At) { Got += (Got.IsEmpty() ? TEXT("") : TEXT("と")) + FString(A.Name); }
		if (Total < A.At && Goal.IsEmpty()) { Goal = TEXT("あと ") + FText::AsNumber(A.At - Total).ToString() + TEXT(" 点で") + A.Name + TEXT("が手に入ります"); }
	}
	const bool bGot = !Got.IsEmpty();
	FString Save = FString::Printf(TEXT("%lld %lld"), Best, Total);
	for (int64 B : Bests) { Save += FString::Printf(TEXT(" %lld"), B); }
	if (!SaveFile.IsEmpty() && !FFileHelper::SaveStringToFile(Save + TEXT("\n"), *SaveFile)) { UE_LOGF(LogTemp, Warning, "SMASH score not saved"); }
	UE_LOGF(LogTemp, Display, "SMASH result score=%lld down=%d best=%lld new=%d got=%d total=%lld waited=%.1f city=%lld", Score, Down, Best, bNew, bGot, Total, Waited, Full);
	if (!ResultText) { return; }
	ResultText->SetText(Num(Score, TEXT(" 点")));
	ResultText->SetColorAndOpacity(bNew ? Orange : White);
	NoteText->SetText(FText::FromString(FString::Printf(TEXT("%ls\n\n壊滅させたビル %d / %d 棟　　これまでの合計 %ls 点\n\n%ls"),
		*((!bNew ? TEXT("この街のベスト ") + FText::AsNumber(Old).ToString() + TEXT(" 点") : Old > 0 ? TEXT("この街の新記録！（これまで ") + FText::AsNumber(Old).ToString() + TEXT(" 点）") : FString(TEXT("この街で最初の記録！")))
			+ (Kind < 0 ? FString() : bNewAll ? FString(TEXT("　　全部の街でも一番！")) : TEXT("　　全部の街のベスト ") + FText::AsNumber(Best).ToString() + TEXT(" 点"))),
		Down, ATower::All.Num(), *FText::AsNumber(Total).ToString(),
		*(bGot ? Got + TEXT("が手に入った！　次の勝負から使えます") : Goal))));
}

void FScoreBoard::Show()
{
	if (!SwitchButton) { return; }
	ScoreText->SetText(Num(FMath::RoundToInt64(Shown), TEXT(" 点")));
	ScoreText->SetVisibility(bDone ? EVisibility::Hidden : EVisibility::HitTestInvisible);
	GainText->SetText(FText::FromString(TEXT("+") + FText::AsNumber((int64)Gain).ToString()));
	GainText->SetVisibility(GainAge < 2 && !bDone ? EVisibility::HitTestInvisible : EVisibility::Hidden);
	GainText->SetRenderOpacity(FMath::Clamp((2 - GainAge) / 0.6f, 0.f, 1.f));
	AmmoText->SetText(FText::FromString(!bChallenge ? FString(TEXT("撃ち放題")) : Ammo > 0 ? FString::Printf(TEXT("残り %d 発"), Ammo) : FString(bDone ? TEXT("弾切れ") : TEXT("弾切れ　崩れ終わるのを待っています"))));
	AmmoText->SetColorAndOpacity(bChallenge && Ammo <= 5 ? Orange : White);
	auto Points = [](int64 N) { return N > 0 ? FText::AsNumber(N).ToString() + TEXT(" 点") : FString(TEXT("まだなし")); };
	BestText->SetText(Best > 0 ? FText::FromString(TEXT("この街のベスト ") + Points(CityBest()) + (Kind < 0 ? FString() : TEXT("　　全部の街 ") + Points(Best))) : OldBest > 0 ? FText::FromString(TEXT("広い街の記録はまだなし　　前の広さのベスト ") + Points(OldBest)) : FText::GetEmpty());
	SwitchText->SetText(FText::FromString(bChallenge ? TEXT("撃ち放題にする") : TEXT("30発勝負をはじめる")));
	for (int32 i = 0; i < Arms; ++i)
	{
		const FArm& A = Arm[i];
		const bool bLocked = Total < A.At;
		ArmText[i]->SetText(FText::FromString(i == 0 ? FString(bTank ? TEXT("大砲") : A.Name) : !bChallenge ? FString(A.Name) + (bLocked ? TEXT("（お試し）") : TEXT("")) : bLocked ? FString(A.Name) + TEXT("　あと ") + FText::AsNumber(A.At - Total).ToString() + TEXT(" 点") : FString::Printf(TEXT("%ls　残り %d"), A.Name, Left[i])));
		ArmText[i]->SetColorAndOpacity(Can((EWeapon)i) ? White : FLinearColor(0.5f, 0.55f, 0.6f));
		ArmButton[i]->SetVisibility(bDone ? EVisibility::Hidden : EVisibility::HitTestInvisible);
	}
	RideText->SetText(FText::FromString(bTank ? TEXT("ヘリに乗る") : TEXT("戦車に乗る")));
	RideButton->SetVisibility(bDone ? EVisibility::Hidden : EVisibility::HitTestInvisible);
	SwitchButton->SetVisibility(bDone ? EVisibility::Hidden : EVisibility::HitTestInvisible);
	CityButton->SetVisibility(CanMove() ? EVisibility::HitTestInvisible : EVisibility::Hidden);
	PeekButton->SetVisibility(!bDone && CanWatch() ? EVisibility::HitTestInvisible : EVisibility::Hidden);
	WatchButton->SetVisibility(CanWatch() ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
	Panel->SetVisibility(bDone ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
}
