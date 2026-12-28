#pragma once
#include "CoreMinimal.h"

class ATower;
class STextBlock;
class SWidget;

/** 点数・残りの弾・結果の画面。崩れた部材の重さに応じて点が入る。 */
struct FScoreBoard
{
	enum class EDo : uint8 { None, Challenge, Free, Retry, NewCity, Watch, Arm }; // Watch=崩れる場面を見る、Challenge=新しい街で勝負、Retry=同じ街で勝負、NewCity=遊び方はそのままで街だけ変える、Arm+n は、n番目の武器を選ぶ
	enum class EWeapon : uint8 { Missile, Laser, Cluster, Orbit, Tank, Num };
	static constexpr int32 MaxAmmo = 30, Arms = (int32)EWeapon::Num;
	/** 名前、これまでの合計がここに届くと30発勝負でも使える点数、1回の勝負で使える数（30発のうちに数える） */
	struct FArm { const TCHAR* Name; int64 At; int32 Max; };
	static const FArm Arm[Arms];

	/** InSaveFile=ベストと合計を残すファイル（空なら残さない）。InOldFile=街が4分の1の広さだったころの記録。読むだけで、書き換えない */
	void Begin(const FString& InSaveFile, const FString& InOldFile, bool bInChallenge);
	/** 街を建て直したとき。0点・30発に戻す。InKind=街の種類（FLayout::Themes の番号。番号0の街では-1） */
	void Reset(int32 InKind);
	/** 30発勝負と撃ち放題を切り替える */
	void SetChallenge(bool bOn);
	/** 選んでいる武器を1発使う。残っていなければ false */
	bool Spend(EWeapon& Out);
	bool bTank = false; // 突撃戦車が動いている
	/** 戦車が爆発し終わった。使い切っていたら、ミサイルに戻す */
	void Settle() { if (!Can(Weapon)) { Weapon = EWeapon::Missile; } }
	void Pick(EWeapon W);
	EWeapon Now() const { return Weapon; }
	int64 Points() const { return Score; }
	/** 見直す場面があるか */
	bool bScene = false;
	/** 見直しの間は、点数の画面を全部消す */
	void Conceal(bool bOn);
	/** ボタンの上にカーソルがあるか。Wider=見た目より広く受け付ける幅、Frac=ボタンの中での位置（0〜1） */
	static bool Over(const TSharedPtr<class SBorder>& B, const FVector2D& Pixel, const FVector2D& Screen, double Wider, FVector2D* Frac = nullptr);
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

	/** 撃ち放題の間は、いつでも見直せる */
	bool CanWatch() const { return bScene && (bDone || !bChallenge); }
	/** 勝負の途中では、うっかり押さないように「ちがう街にする」を出さない */
	bool CanMove() const { return !bDone && (!bChallenge || Ammo == MaxAmmo); }

	/** 今の街の種類のベスト。低い街は崩れの連鎖が少なく点が伸びにくいので、種類ごとに競う */
	int64& CityBest() { return Kind < 0 ? Best : Bests[Kind]; }

	static constexpr int32 Kinds = 8;
	int64 Bests[Kinds] = {};
	int32 Kind = -1;
	FString SaveFile;
	bool bChallenge = true, bDone = false;
	EWeapon Weapon = EWeapon::Missile;
	int32 Ammo = MaxAmmo, Left[Arms] = {}, Down = 0;
	int64 Score = 0, Best = 0 /* 全部の街を通して */, Total = 0, Full = 0; // Full=街全体の重さ（トン）
	static constexpr double Perfect = 776457 * 4; // 街を全部崩したときの点数。広げる前の4倍にして、1棟あたりの点を前とそろえる
	int64 OldBest = 0; // 広げる前の街のベスト
	double Shown = 0, Gain = 0;
	float Timer = 0, GainAge = 9, Quiet = 0, Waited = 0, DoneAge = 0;
	TSharedPtr<STextBlock> ScoreText, GainText, AmmoText, BestText, SwitchText, ResultText, NoteText, ArmText[Arms];
	TSharedPtr<SWidget> Panel, Roots[3];
	TSharedPtr<class SBorder> SwitchButton, WatchButton, PeekButton, AgainButton, RetryButton, FreeButton, CityButton, ArmButton[Arms];
};
