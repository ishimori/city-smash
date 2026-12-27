#include "ScoreBoard.h"
#include "Tower.h"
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
static FText Num(int64 N, const TCHAR* Unit) { return FText::FromString(FText::AsNumber(N).ToString() + Unit); }

void FScoreBoard::Begin(const FString& InSaveFile, bool bInChallenge)
{
	SaveFile = InSaveFile;
	bChallenge = bInChallenge;
	FString S;
	if (!SaveFile.IsEmpty() && FFileHelper::LoadFileToString(S, *SaveFile))
	{
		TArray<FString> P; S.ParseIntoArrayWS(P);
		if (P.Num() >= 2) { Best = FCString::Atoi64(*P[0]); Total = FCString::Atoi64(*P[1]); }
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
	UGameViewportClient* View = GEngine->GameViewport;
	View->AddViewportWidgetContent(
		SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(FMargin(0, 16)).Visibility(EVisibility::HitTestInvisible)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[ Text(ScoreText, TEXT("Bold"), 40, White) ]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[ Text(GainText, TEXT("Bold"), 26, Orange) ]
		]);
	View->AddViewportWidgetContent(
		SNew(SBox).HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(FMargin(28, 20)).Visibility(EVisibility::HitTestInvisible)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[ Text(AmmoText, TEXT("Bold"), 30, White) ]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)[ Text(BestText, TEXT("Regular"), 17, Pale) ]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(FMargin(0, 12, 0, 0))[ Button(MissileButton, MissileText, 18, TEXT("ミサイル")) ]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(FMargin(0, 14, 0, 0))[ Button(LaserButton, LaserText, 18, TEXT("レーザー")) ]
		]);
	View->AddViewportWidgetContent(
		SNew(SBox).HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(28, 24)).Visibility(EVisibility::HitTestInvisible)
		[ Button(SwitchButton, SwitchText, 16, TEXT("")) ]);
	View->AddViewportWidgetContent(
		SAssignNew(Panel, SBox).HAlign(HAlign_Center).VAlign(VAlign_Center).Visibility(EVisibility::Collapsed)
		[
			SNew(SBorder).BorderImage(&Plate).BorderBackgroundColor(FLinearColor(0.01f, 0.02f, 0.04f, 0.82f)).Padding(FMargin(56, 30))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[ Text(ResultText, TEXT("Bold"), 54, White) ]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(FMargin(0, 10, 0, 24))[ Text(NoteText, TEXT("Regular"), 20, Pale) ]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0)[ Button(AgainButton, Label, 22, TEXT("もう1回")) ]
					+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0)[ Button(FreeButton, Label, 22, TEXT("撃ち放題で続ける")) ]
				]
			]
		]);
}

void FScoreBoard::Reset()
{
	bDone = false;
	Weapon = EWeapon::Missile; Lasers = MaxLaser;
	Ammo = MaxAmmo; Down = 0; Score = 0;
	Shown = Gain = 0; Timer = Quiet = Waited = DoneAge = 0; GainAge = 9;
	Show();
}

void FScoreBoard::SetChallenge(bool bOn)
{
	bChallenge = bOn;
	bDone = false;
	if (!CanLaser()) { Weapon = EWeapon::Missile; }
	Show();
}

void FScoreBoard::Pick(EWeapon W) { if (W == EWeapon::Missile || CanLaser()) { Weapon = W; } }

bool FScoreBoard::Spend(EWeapon& Out)
{
	if (bChallenge && Ammo <= 0) { return false; }
	Out = Weapon;
	if (bChallenge)
	{
		--Ammo;
		if (Weapon == EWeapon::Laser && --Lasers <= 0) { Weapon = EWeapon::Missile; }
	}
	Gain = 0; // 「+N」は、最後に撃ってから増えた分
	return true;
}

FScoreBoard::EDo FScoreBoard::Under(const FVector2D& Pixel, const FVector2D& Screen) const
{
	const TSharedPtr<SViewport> View = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetGameViewportWidget() : nullptr;
	if (!View || !SwitchButton || Screen.X < 1 || Screen.Y < 1) { return EDo::None; }
	const FGeometry& G = View->GetCachedGeometry();
	const FVector2D At(G.LocalToAbsolute(Pixel / Screen * FVector2D(G.GetLocalSize())));
	// 少し外れただけで弾を無駄に撃たないように、見た目よりひとまわり広く受け付ける
	const double Wider = 14 * G.GetAbsoluteSize().X / FMath::Max(1.0, (double)G.GetLocalSize().X);
	auto In = [&](const TSharedPtr<SBorder>& B)
	{
		const FGeometry& R = B->GetCachedGeometry();
		return FBox2D(FVector2D(R.GetAbsolutePosition()), FVector2D(R.GetAbsolutePosition()) + FVector2D(R.GetAbsoluteSize())).ExpandBy(Wider).IsInside(At);
	};
	if (bDone)
	{
		if (DoneAge < 0.8f) { return EDo::None; } // 撃っている勢いで、出たばかりのボタンを押してしまわないように
		return In(AgainButton) ? EDo::Challenge : In(FreeButton) ? EDo::Free : EDo::None;
	}
	if (In(MissileButton)) { return EDo::Missile; }
	if (In(LaserButton)) { return EDo::Laser; }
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
		const int64 Now = FMath::RoundToInt64(Lost / 1000);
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
	Paint(MissileButton, Hover == EDo::Missile, Weapon == EWeapon::Missile);
	Paint(LaserButton, Hover == EDo::Laser && CanLaser(), Weapon == EWeapon::Laser);
	Paint(AgainButton, bDone && Hover == EDo::Challenge, true);
	Paint(FreeButton, bDone && Hover == EDo::Free, false);
}

void FScoreBoard::Finish()
{
	bDone = true; DoneAge = 0; Shown = Score;
	const bool bNew = Score > Best;
	const int64 Old = Best;
	Best = FMath::Max(Best, Score);
	const bool bGot = Total < LaserAt && Total + Score >= LaserAt;
	Total += Score;
	if (!SaveFile.IsEmpty() && !FFileHelper::SaveStringToFile(FString::Printf(TEXT("%lld %lld\n"), Best, Total), *SaveFile)) { UE_LOGF(LogTemp, Warning, "SMASH score not saved"); }
	UE_LOGF(LogTemp, Display, "SMASH result score=%lld down=%d best=%lld new=%d got=%d total=%lld waited=%.1f city=%lld", Score, Down, Best, bNew, bGot, Total, Waited, Full);
	if (!ResultText) { return; }
	ResultText->SetText(Num(Score, TEXT(" 点")));
	ResultText->SetColorAndOpacity(bNew ? Orange : White);
	NoteText->SetText(FText::FromString(FString::Printf(TEXT("%ls\n\n壊滅させたビル %d / %d 棟　　これまでの合計 %ls 点\n\n%ls"),
		*(!bNew ? TEXT("ベスト ") + FText::AsNumber(Best).ToString() + TEXT(" 点") : Old > 0 ? TEXT("新記録！（これまで ") + FText::AsNumber(Old).ToString() + TEXT(" 点）") : FString(TEXT("最初の記録！"))),
		Down, ATower::All.Num(), *FText::AsNumber(Total).ToString(),
		*(bGot ? FString(TEXT("レーザーが手に入った！　次の勝負から使えます")) : Total < LaserAt ? TEXT("あと ") + FText::AsNumber(LaserAt - Total).ToString() + TEXT(" 点でレーザーが手に入ります") : FString()))));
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
	BestText->SetText(Best > 0 ? FText::FromString(TEXT("ベスト ") + FText::AsNumber(Best).ToString() + TEXT(" 点")) : FText::GetEmpty());
	SwitchText->SetText(FText::FromString(bChallenge ? TEXT("撃ち放題にする") : TEXT("30発勝負をはじめる")));
	LaserText->SetText(FText::FromString(!bChallenge ? FString(Total < LaserAt ? TEXT("レーザー（お試し）") : TEXT("レーザー")) : Total < LaserAt ? TEXT("レーザー　あと ") + FText::AsNumber(LaserAt - Total).ToString() + TEXT(" 点") : FString::Printf(TEXT("レーザー　残り %d"), Lasers)));
	LaserText->SetColorAndOpacity(CanLaser() ? White : FLinearColor(0.5f, 0.55f, 0.6f));
	MissileButton->SetVisibility(bDone ? EVisibility::Hidden : EVisibility::HitTestInvisible);
	LaserButton->SetVisibility(bDone ? EVisibility::Hidden : EVisibility::HitTestInvisible);
	SwitchButton->SetVisibility(bDone ? EVisibility::Hidden : EVisibility::HitTestInvisible);
	Panel->SetVisibility(bDone ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
}
