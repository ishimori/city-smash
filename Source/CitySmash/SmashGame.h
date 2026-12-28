#pragma once
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "Dust.h"
#include "Replay.h"
#include "ScoreBoard.h"
#include "Street.h"
#include "Tower.h"
#include "SmashGame.generated.h"

UCLASS()
class ASmashGameMode : public AGameModeBase
{
	GENERATED_BODY()
public:
	ASmashGameMode();
};

/** ヘリを飛ばして撃つ。ふだんはマウスだけで操作し、Vで眺めるカメラ・キーボード操縦に切り替わる。 */
/** 押した向きへ、離した後もしばらく動き続けるキー1組 */
struct FGlide
{
	float Power = 0, Coast = 0, Held = 0, Last = 1; // 今の強さ（-1〜1）、離してからの秒数、押している秒数、最後に押した向き
	float Brake = 0, Since = 9;                     // 止めるために押しているキーの向き（0=止めていない）、止めるキーを押してからの秒数
	/** bMoving=実際に動いているか。街の端で止まっているときは、逆を押したらすぐ戻る */
	float Step(bool bPlus, bool bMinus, bool bHitPlus, bool bHitMinus, bool bMoving, float Dt, float Keep);
	void Set(float To) { Power = To; Coast = Held = Brake = 0; }
};

UCLASS()
class ASmashPawn : public APawn
{
	GENERATED_BODY()
public:
	ASmashPawn();
	virtual void BeginPlay() override;
	virtual void Tick(float Dt) override;

private:
	struct FMissile { TObjectPtr<AActor> Actor; FVector Pos, Vel; float Life = 0; FVector Trail = FVector::ZeroVector; bool bBomb = false, bMain = true; }; // bBomb=クラスターの子爆弾、bMain=下の階でも爆発する
	/** 今の番号（CityNo）の街を建て直す */
	void ResetTower();
	int32 CityNo = -1, SeenCity = -1; // SeenCity=最後に建てた街
	int32 NextCity();
	TArray<int32> Recent; // 最近の街の性格。続けて似た街を出さない
	/** 画面に大きく、しばらく出す */
	void Announce(const FString& Words);
	FString BannerText;
	UPROPERTY() TArray<TObjectPtr<AActor>> Parks;
	void MakeTypes();
	void MakeGround();
	void MakeSky();
	/** 0=昼 1=夕暮れ 2=夜。光と、街の明かり */
	void SetHour(int32 Hour);
	UPROPERTY() TObjectPtr<class ADirectionalLight> Sun;
	UPROPERTY() TObjectPtr<class ASkyLight> Fill;
	UPROPERTY() TObjectPtr<class USkyAtmosphereComponent> Atmos;
	UPROPERTY() TObjectPtr<class UInstancedStaticMeshComponent> Bulbs; // 橋と対岸の明かり
	UPROPERTY() TObjectPtr<class UPointLightComponent> HeliLamp;
	TArray<FVector> BridgeLamps;
	float Lit = 0; // 今の時間帯の、窓明かりの度合い
	static FVector Lot(int32 i);
	/** 本格的な計算で崩れている最中のビルの数 */
	int32 NumBusy() const;
	/** 街じゅうのビルのうち、線分が最初に当たる位置 */
	bool Trace(const FVector& A, const FVector& B, float& OutT, bool bStandingOnly = false, ATower** Which = nullptr) const;
	void Fire(const FVector& From, const FVector& Dir);
	/** 線の上のビルを、手前から順に全部貫く */
	void FireLaser(const FVector& From, const FVector& Dir);
	/** 焼き切った所の光・火花・煙 */
	void Burn(const FVector& P, const FVector& Dir, bool bFirst);
	void UpdateMissiles(float Dt);
	/** 真上へ上がり、狙った場所の上で分かれて降り注ぐ */
	void FireCluster(const FVector& From, const FVector& Dir);
	void UpdateClusters(float Dt);
	struct FCluster { TObjectPtr<AActor> Actor; FVector Path[4]; FVector Target, Trail; float Age = 0; };
	TArray<FCluster> Clusters;
	/** 空から光の柱を落とし、衝撃波を広げる */
	void FireOrbit(const FVector& From, const FVector& Dir);
	void UpdateOrbits(float Dt);
	/** 撃った向きの先にある場所。空を狙ったときは、その方向の街の上 */
	FVector Mark(const FVector& From, const FVector& Dir) const;
	/** Beam[0〜2]=狙いを定める細い光、Beam[3〜5]=柱の芯・光・もや */
	struct FOrbit { TWeakObjectPtr<AActor> Beam[6]; TWeakObjectPtr<class UMaterialInstanceDynamic> Paint[6]; FVector Target; float Age = 0, Ring = 0; bool bStruck = false, bMelting = false; TArray<TWeakObjectPtr<ATower>> Ahead; };
	TArray<FOrbit> Orbits;
	UPROPERTY() TObjectPtr<class UMaterialInterface> PillarPaint;
	/** 光の棒を1本。Aの側からBの側へ向けて、太さRadius、明るさPower */
	void SetRod(AActor* A, class UMaterialInstanceDynamic* M, const FVector& P, const FVector& Q, double Radius, float Power);
	void AutoTest(float Dt);
	void UpdateChain(float Dt, float Real);
	void MakeHeli();
	enum class EMode : uint8 { Mouse, Orbit, Keys };
	void SetMode(EMode NewMode);
	bool Cursor(APlayerController* PC, FVector2D& Out) const;
	/** 視線が指している場所。建物なら true */
	bool Pick(const FVector& From, const FVector& Dir, FVector& Out, ATower** Which = nullptr) const;
	void FireAt(const FVector& Target, const FVector& Look);
	/** それぞれの操作から、ヘリが進みたい速度を決める */
	FVector SteerByKeys(APlayerController* PC, float Real);
	/** 回る強さ（X、右が正）と、進む強さ（Y、街へ向かうほうが正）。どちらも-1〜1 */
	FVector2D SteerByMouse(APlayerController* PC, float Real);
	/** 左クリックで撃つ・左ドラッグで見回す・スクロール。カーソルの場所を返す */
	FVector2D AimByMouse(APlayerController* PC);
	/** 右ボタンを押したまま、押した所からどれだけ動かしたか（X=右、Y=上。-1〜1） */
	FVector2D LeanByMouse(APlayerController* PC, const FVector2D& Mouse);
	// 突撃戦車（Tank.cpp）
	void MakeTank();
	void TurnTracks(double Left, double Right);
	void ShowTank(bool bOn);
	/** Foot=足もと、Hull=車体の向き、Size=大きさ */
	void PoseTank(const FVector& Foot, const FQuat& Hull, float Size);
	void DropTank(const FVector& From, const FVector& Dir);
	void BlowTank();
	void UpdateTank(float Dt);
	void FallTank(float Dt);
	void RunTank(float Dt);
	void BurstTank();
	void SpreadBurst(float Dt);
	ATower* NextGoal() const;
	void Ram(const FVector& Next, const FVector& Way);
	/** 衝撃波が届いたビルを崩す。真ん中から Near までは上から下まで砕き、外側は外へ倒す */
	void PushOver(ATower* X, const FVector& Center, float Reach, double Near);
	/** 地面を走る土煙の輪 */
	void DustRing(const FVector& Center, double From, double To, int32 Num);
	/** Age=今の段階に入ってからの秒数 Turn=曲がる速さ（度/秒） Drag=ビルを押して落ちた速さの割合 Kick=砲身の光 Lie=坂や瓦礫での傾き Rock=ばねで揺れている傾き（X=前後 Y=左右） Gone=履帯の進み（左・右） Ring=自爆の衝撃波が届いた所 Ahead=まだ届いていないビル Goal=次に突っ込むビル Lost=もう狙わないビル Chase=狙い始めてからの秒数 */
	struct FDrive
	{
		enum class EStage : uint8 { None, Drop, Run, Fuse, Burst } Stage = EStage::None;
		float Age = 0, Size = 1, Rumble = 0, Ring = 0, Puff = 0; int32 Rams = 0;
		FVector Pos = FVector::ZeroVector, Trail = FVector::ZeroVector, Hot = FVector::ZeroVector, Path[4];
		double Yaw = 0, Speed = 0, Turn = 0, Drag = 1, Kick = 0, Gone[2] = {};
		FQuat Lie = FQuat::Identity, Hull = FQuat::Identity; FVector2D Rock = FVector2D::ZeroVector, RockVel = FVector2D::ZeroVector;
		TWeakObjectPtr<ATower> Goal, Lost; float Chase = 0; TArray<TWeakObjectPtr<ATower>> Ahead;
	};
	FDrive Drive;
	FReplay::FTank TankNow() const { return { Drive.Stage != FDrive::EStage::None && Drive.Stage != FDrive::EStage::Burst, Drive.Pos, Drive.Hull, Drive.Size }; }
	UPROPERTY() TObjectPtr<AActor> TankBody;
	UPROPERTY() TArray<TObjectPtr<class UStaticMeshComponent>> TankParts;
	UPROPERTY() TObjectPtr<USceneComponent> TankUpper;
	UPROPERTY() TObjectPtr<class UInstancedStaticMeshComponent> TankLinks;
	UPROPERTY() TObjectPtr<class UInstancedStaticMeshComponent> TankPads;
	UPROPERTY() TObjectPtr<class UInstancedStaticMeshComponent> TankWheels;
	UPROPERTY() TObjectPtr<class UInstancedStaticMeshComponent> TankGears;
	UPROPERTY() TObjectPtr<class UInstancedStaticMeshComponent> TankFans;
	UPROPERTY() TObjectPtr<USceneComponent> Turret;
	UPROPERTY() TObjectPtr<USceneComponent> Barrel;
	UPROPERTY() TObjectPtr<class UPointLightComponent> TankLamp;
	void StartRing();
	void TickRing(const FVector2D& Push, float Real);
	double RingFloor(const FVector& P) const;
	void FlyFree(const FVector& Want, float HeliDt);
	/** Rich=炎や火花の量（1で普通） */
	void Explode(const FVector& P, float Rich = 1);
	void TickHeli(APlayerController* PC, float Real);
	void TickOrbit(APlayerController* PC, float Real);
	/** 崩れる場面の見直し。その間、街の時間は止めておく */
	void StartReplay();
	void StopReplay();
	void Freeze(bool bOn);
	void TickReplay(APlayerController* PC, float Real);
	FReplay Replay;
	FVector ViewAt = FVector::ZeroVector, TViewAt = FVector::ZeroVector; // 見直しで真ん中に見る所
	float ViewYaw = 0, ViewPitch = 0, ViewDist = 0, TViewYaw = 0, TViewPitch = 0, TViewDist = 0;
	bool bBar = false; // 帯を押したまま動かしている
	void PlaceCamera(const FVector& P, FRotator R, float Real);
	AActor* SpawnMesh(class UStaticMesh* Mesh);
	float Loud(const FVector& P) const;
	AActor* SpawnShape(const TCHAR* Mesh, const FVector& Pos, const FVector& Scale, const FLinearColor& Color, bool bCollide);

	UPROPERTY() TObjectPtr<class UCameraComponent> Camera;
	UPROPERTY() TArray<TObjectPtr<ATower>> Towers;
	UPROPERTY() TObjectPtr<ATower> Tower;              // いま見ているビル（最後に撃ったビル）
	UPROPERTY() TArray<TObjectPtr<UTowerType>> Types;  // ビルの型。壊れにくさの数値が変わったときだけ作り直す
	FString TypesKey;
	UPROPERTY() TObjectPtr<ATower> Star;               // その街の目玉の建物。始めの画面に入れる（ない街もある）
	UPROPERTY() TArray<TObjectPtr<ATower>> Stars;      // 散らした分も合わせた、目玉の建物の全部
	UPROPERTY() TArray<TObjectPtr<class UInstancedStaticMeshComponent>> Shells; // 型ごとに、壊れていないビルをまとめて描く
	UPROPERTY() TObjectPtr<class USmashSound> Sound;
	UPROPERTY() TObjectPtr<AActor> Heli;
	UPROPERTY() TObjectPtr<class UStaticMesh> MissileMesh;
	UPROPERTY() TObjectPtr<USceneComponent> Rotor;
	UPROPERTY() TObjectPtr<USceneComponent> TailRotor;
	TSharedPtr<class STextBlock> Hint, Reticle;
	UPROPERTY() TArray<TObjectPtr<AActor>> Keep;
	TArray<FMissile> Missiles;
	struct FFlash { TWeakObjectPtr<AActor> Actor; float Age = 0, Peak = 0, Life = 0.45f; };
	TArray<FFlash> Flashes;
	/** 光の線。芯・光・もやの3重で、根もとは細く、先は太い */
	struct FBeam { TWeakObjectPtr<AActor> Head[3], Body[3]; TWeakObjectPtr<class UMaterialInstanceDynamic> Paint[6]; FVector From, End, Muzzle, Pin; bool bFollow = false; float Age = 0;
		/** なぎ払い：もう焼いたビルと、その場所・回数 */
		struct FCut { TWeakObjectPtr<ATower> X; FVector At; int32 Num; };
		TArray<FCut> Cuts; FVector Ground; double Reach = 0; float Wait = 0; int32 Burns = 0; };
	FVector AimAt; // 最後に狙った場所
	void UpdateBeams(float Dt);
	/** 光が出ている間、カーソルの先を追わせ、通ったビルを焼く */
	void SweepBeam(FBeam& B, float Dt);
	/** 起動直後の1秒だけ、壊れたビルとレーザーを見えない形で描いておく */
	void WarmUp(float Real);
	float WarmLeft = 1;
	TWeakObjectPtr<ATower> WarmTower;
	TArray<TWeakObjectPtr<AActor>> WarmBeams;
	UPROPERTY() TObjectPtr<class UStaticMesh> BeamHead;
	UPROPERTY() TObjectPtr<class UMaterialInterface> BeamPaint;
	TArray<FBeam> Beams;
	struct FSecond { float Wait; TWeakObjectPtr<ATower> Target; FVector Pos, Dir; float Length = 0, Size = 1; bool bFirst = true; }; // Length>0 はレーザー
	TArray<FSecond> Seconds; // 少し遅れて、下の階で起きる2回目の爆発
	void BlastAt(const FVector& Entry, const FVector& Deep, const FVector& Dir, float Size);
	void UpdateDust(float Dt);
	FDust Dust;
	FStreet Street;
	FScoreBoard Board;
	bool bUiClick = false; // このコマのクリックは、画面のボタンを押した
	FTuning Tuning;

	EMode Mode = EMode::Mouse;
	// 街の周りを回る操作（EMode::Mouse）。角度は街の真ん中から見たヘリの方角（度）
	double RingAngle = 60, RingSpeed = 0, RingPush = 0; // RingPush=崩れたビルから外へよけている量
	double RingOut = 0, RingGo = 0, RingLift = 0;       // 前後のキーで動いた分、その速さ、屋根をよけて上がった高さ
	float RingZoom = 0.5f, TRingZoom = 0.5f;
	FGlide Round, Forth;                                // 左右、前後
	void Halt() { Round = Forth = FGlide(); RingSpeed = RingGo = 0; bStick = false; }
	FRotator LookOff = FRotator::ZeroRotator;           // 見回して、街の正面からずらした向き
	bool bStick = false; FVector2D StickFrom = FVector2D::ZeroVector; // 右ボタンを押したまま動かしている
	FVector2D AutoCursor = FVector2D(0.5, 0.5);
	int32 SeenSnaps = 0; float AutoSlowLeft = 0, AutoSlowWait = 0;
	FVector HeliPos = FVector::ZeroVector, HeliVel = FVector::ZeroVector;
	FRotator Aim = FRotator::ZeroRotator, HeliRot = FRotator::ZeroRotator;
	float Pod = 1;                 // 左右の発射口を交互に使う
	float Slow = 1;                // 今の時間の進み方（1が普通）
	float Shake = 0, ShakeTime = 0;
	float MouseWait = 0; FVector2D AutoMouse = FVector2D::ZeroVector;
	float ChainTimer = 0; int32 Chain = 0; TSharedPtr<class STextBlock> Banner; float BannerLeft = 0;
	int32 LastReleased = 0; float CrunchTimer = 0, RumbleTimer = 0, Rumble = 0;

	float Yaw = 65, Pitch = -8, Dist = 17000, TYaw = 65, TPitch = -8, TDist = 17000;
	bool bPressed = false; float Dragged = 0; FVector2D LastMouse = FVector2D::ZeroVector, PressMouse = FVector2D::ZeroVector;

	// 自動確認用（-Auto="秒,方位,高さ;…" -Keys="秒,キー,値;…" -Shots="秒,秒…" -ShotDir=… -Record）。秒はスローに関係なく実時間
	struct FAutoShot { float Time, Yaw, Z; };
	struct FAutoKey { float Time; FKey Key; float Value; };
	TArray<FAutoKey> AutoKeys;
	TArray<FAutoShot> AutoFire; TArray<float> AutoShots; FString ShotDir; float AutoTime = 0; bool bAuto = false;
	double CostGame = 0, CostRender = 0, CostGpu = 0;
	double SecTurn = 0, SecMove = 0; FRotator LastCamRot = FRotator::ZeroRotator; FVector LastCamPos = FVector::ZeroVector; // 画面の動きの量
	float CamPull = 1; double CamLift = 0;
	float SecSum = 0, SecMax = 0; int32 SecCount = 0; double SecGame = 0;
	double CostPawn = 0, CostDust = 0, CostTape = 0; // 1秒ごとの内訳（秒）
	float FrameMax = 0, FrameSum = 0; int32 FrameCount = 0;
};
