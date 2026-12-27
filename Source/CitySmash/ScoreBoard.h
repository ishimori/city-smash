#pragma once
#include "CoreMinimal.h"

class ATower;
class STextBlock;
class SWidget;

/** 点数・残りの弾・結果の画面。崩れた部材の重さ1トンが1点。 */
struct FScoreBoard
{
	enum class EDo : uint8 { None, Challenge, Free, Retry, NewCity, Arm }; // Challenge=新しい街で勝負、Retry=同じ街で勝負、NewCity=遊び方はそのままで街だけ変える、Arm+n は、n番目の武器を選ぶ
	enum class EWeapon : uint8 { Missile, Laser, Cluster, Orbit, Num };
	static constexpr int32 MaxAmmo = 30, Arms = (int32)EWeapon::Num;
	/** 名前、これまでの合計がここに届くと30発勝負でも使える点数、1回の勝負で使える数（30発のうちに数える） */
	struct FArm { const TCHAR* Name; int64 At; int32 Max; };
	static const FArm Arm[Arms];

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
	void Log(float Time) const { UE_LOGF(LogTemp, Display, "SMASH score %.0f score=%lld down=%d ammo=%d done=%d weapon=%d lasers=%d clusters=%d orbits=%d total=%lld", Time, Score, Down, Ammo, bDone, (int32)Weapon, Left[1], Left[2], Left[3], Total); }

private:
	void Finish();
	void Show();
	/** 今の遊び方で、その武器を選べるか */
	bool Can(EWeapon W) const { return !bChallenge || (Total >= Arm[(int32)W].At && Left[(int32)W] > 0); }

	/** 勝負の途中では、うっかり押さないように「ちがう街にする」を出さない */
	bool CanMove() const { return !bDone && (!bChallenge || Ammo == MaxAmmo); }

	FString SaveFile;
	bool bChallenge = true, bDone = false;
	EWeapon Weapon = EWeapon::Missile;
	int32 Ammo = MaxAmmo, Left[Arms] = {}, Down = 0;
	int64 Score = 0, Best = 0, Total = 0, Full = 0; // Full=街を全部崩したときの点数
	double Shown = 0, Gain = 0;
	float Timer = 0, GainAge = 9, Quiet = 0, Waited = 0, DoneAge = 0;
	TSharedPtr<STextBlock> ScoreText, GainText, AmmoText, BestText, SwitchText, ResultText, NoteText, ArmText[Arms];
	TSharedPtr<SWidget> Panel;
	TSharedPtr<class SBorder> SwitchButton, AgainButton, RetryButton, FreeButton, CityButton, ArmButton[Arms];
};
