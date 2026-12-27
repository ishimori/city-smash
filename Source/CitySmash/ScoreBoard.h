#pragma once
#include "CoreMinimal.h"

class ATower;
class STextBlock;
class SWidget;

/** 点数・残りの弾・結果の画面。崩れた部材の重さ1トンが1点。 */
struct FScoreBoard
{
	enum class EDo : uint8 { None, Challenge, Free, Missile, Laser };
	enum class EWeapon : uint8 { Missile, Laser };
	static constexpr int32 MaxAmmo = 30, MaxLaser = 3; // レーザーも30発のうちに数える
	static constexpr int64 LaserAt = 1000000;          // これまでの合計がここに届くと、30発勝負でも使える

	/** InSaveFile=ベストと合計を残すファイル（空なら残さない） */
	void Begin(const FString& InSaveFile, bool bInChallenge);
	/** 街を建て直したとき。0点・30発に戻す */
	void Reset();
	/** 30発勝負と撃ち放題を切り替える */
	void SetChallenge(bool bOn);
	/** 選んでいる武器を1発使う。残っていなければ false */
	bool Spend(EWeapon& Out);
	void Pick(EWeapon W);
	EWeapon Now() const { return Weapon; }
	/** 押せるボタンの上にカーソルがあるか */
	EDo Under(const FVector2D& Pixel, const FVector2D& Screen) const;
	/** InAir=まだ爆発していない弾の数、Dt=スローで遅くなる時間、Real=実時間 */
	void Tick(float Dt, float Real, const TArray<TObjectPtr<ATower>>& Towers, int32 InAir, EDo Hover);
	/** 確認用：今の点数をログに出す */
	void Log(float Time) const { UE_LOGF(LogTemp, Display, "SMASH score %.0f score=%lld down=%d ammo=%d done=%d weapon=%d lasers=%d total=%lld", Time, Score, Down, Ammo, bDone, (int32)Weapon, Lasers, Total); }

private:
	void Finish();
	void Show();
	/** 今の遊び方で、レーザーを選べるか */
	bool CanLaser() const { return !bChallenge || (Total >= LaserAt && Lasers > 0); }

	FString SaveFile;
	bool bChallenge = true, bDone = false;
	EWeapon Weapon = EWeapon::Missile;
	int32 Ammo = MaxAmmo, Lasers = MaxLaser, Down = 0;
	int64 Score = 0, Best = 0, Total = 0, Full = 0; // Full=街を全部崩したときの点数
	double Shown = 0, Gain = 0;
	float Timer = 0, GainAge = 9, Quiet = 0, Waited = 0, DoneAge = 0;
	TSharedPtr<STextBlock> ScoreText, GainText, AmmoText, BestText, SwitchText, ResultText, NoteText, MissileText, LaserText;
	TSharedPtr<SWidget> Panel;
	TSharedPtr<class SBorder> SwitchButton, AgainButton, FreeButton, MissileButton, LaserButton;
};
