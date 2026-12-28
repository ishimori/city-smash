#pragma once
#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class ATower;
class FDust;
class FStreet;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class USmashSound;
class UStaticMesh;
class UTowerType;
class STextBlock;
class SWidget;
struct FTuning;

/** 崩れる場面の見直し。街の動きを裏で記録しておき、一番大きく崩れた場面を「身代わりのビル」で流す。本物の街には触れない。 */
class FReplay
{
public:
	enum class EDo : uint8 { None, Back, Again, Pause, Speed, Bar };

	/** 突撃戦車の、足もと・向き・大きさ。いないときは bOn=false */
	struct FTank { bool bOn = false; FVector P = FVector::ZeroVector; FQuat Hull = FQuat::Identity; float Size = 1; };

	void Begin(UWorld* InWorld, FStreet& InStreet, FDust& InDust, USmashSound* InSound);
	/** 新しい街。記録を捨てる */
	void Clear();

	// 記録
	double Now() const { return Clock; }
	/** ミサイル・光線・爆発の明かり。消えるまで動きを記録する */
	void AddProp(AActor* A);
	/** 1発撃った */
	void Shot() { Shots.Add(Clock); }
	void Record(double Dt, const TArray<TObjectPtr<ATower>>& Towers, int64 Score, const FVector& HeliPos, const FRotator& HeliRot, const FTank& Tank);
	/** 見直すほど崩れたか */
	bool HasScene() const { return Marks.Num() && Marks.Last().Score > 3000; }

	// 再生
	bool IsOn() const { return bOn; }
	void Start(const TArray<TObjectPtr<ATower>>& Towers, const FTuning& Tuning);
	void Stop();
	/** 流す。Eye・Viewは見ている位置と向き、Aimは画面の真ん中に見る所 */
	void Play(float Real, const FVector& Eye, const FVector& Aim, const FRotator& View, EDo Hover);
	EDo Under(const FVector2D& Pixel, const FVector2D& Screen, float& Frac) const;
	/** 帯の上での、横の位置（0〜1） */
	float BarAt(const FVector2D& Pixel, const FVector2D& Screen) const;
	/** 視線が指している所 */
	FVector PickAt(const TArray<TObjectPtr<ATower>>& Towers, const FVector& From, const FVector& Dir) const;
	void Press(EDo Do, float Frac);
	/** 音の高さに使う、今の速さ */
	float Pitch() const { return bPaused ? 1 : FMath::Max(0.45f, Rate()); }
	/** 見始めるのにちょうどよい場所と向き */
	void BestView(const TArray<TObjectPtr<ATower>>& Towers, FVector& Center, float& Dist, float& Yaw, float& Pitch) const;
	/** その時刻のヘリと戦車 */
	void HeliAt(FVector& Pos, FRotator& Rot, FTank& Tank) const;
	/** 確認用 */
	double At() const { return Time; }

private:
	/** かけら1つの、位置・向き・大きさ（16バイト） */
	struct FKey
	{
		uint16 Bone; int16 P[3], Q[3]; uint8 Sxy, Sz;
		static FKey Pack(int32 Bone, const FTransform3f& T);
		FTransform3f Open() const;
		bool Differs(const FKey& O) const;
	};
	struct FFrame { double T; TArray<FKey> Keys; float Look[8]; float Lost; };
	/** ビル1棟の記録 */
	struct FTrack
	{
		TWeakObjectPtr<ATower> Real; TStrongObjectPtr<UTowerType> Type; FVector At;
		TArray<FFrame> Frames; TArray<FKey> Last; double Next = 0;
		// 再生用
		TWeakObjectPtr<ATower> Ghost; TArray<FTransform3f> State, Snap; int32 Cur = -1, SnapCur = -1; bool bShown = false, bDirty = true; TArray<FTransform> Out;
	};
	struct FSample { double T; FVector P; FQuat Q; FVector S; float Power; FLinearColor Axis; };
	struct FProp
	{
		TWeakObjectPtr<AActor> Live, Copy; TStrongObjectPtr<UStaticMesh> Mesh; TStrongObjectPtr<UMaterialInterface> Paint; FLinearColor Color; float Reach = 0; // Reach>0 は明かり
		TArray<FSample> Path;
	};
	struct FMark { double T; int64 Score; };
	struct FHeli { double T; FVector P; FQuat Q; FTank Tank; };

	float Rate() const { static const float R[] = { 0.4f, 1, 0.15f }; return R[Speed]; }
	void ChooseScene();
	void Seek(double T);
	void Advance(double T);
	void ShowTracks();
	/** 視点と見たい所の間に立っている、この場面と関係のないビルを消す */
	void CutAway(const FVector& Eye, const FVector& Aim);
	TSet<const ATower*> Cut;
	void ShowProps();
	AActor* MakeCopy(const FProp& P) const;

	UWorld* World = nullptr; FStreet* Street = nullptr; FDust* Dust = nullptr; USmashSound* Sound = nullptr;
	double Clock = 0, NextMark = 0; int64 Bytes = 0; double FullAt = -1; // FullAt=記録がいっぱいになった時刻
	TArray<FTrack> Tracks; TMap<TWeakObjectPtr<ATower>, int32> TrackOf;
	TArray<FProp> Props; TArray<int32> LiveProps;
	TArray<double> Shots; TArray<FMark> Marks; TArray<FHeli> Heli;

	bool bOn = false, bPaused = false; int32 Speed = 0;
	double T0 = 0, T1 = 0, Time = 0; int64 Gain = 0; float Hold = 0;
	TSharedPtr<SWidget> Panel;
	TSharedPtr<STextBlock> Title, PauseText, SpeedText;
	TSharedPtr<class SBorder> Button[5];
	TSharedPtr<class SBox> Fill;
};
