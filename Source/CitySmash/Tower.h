#pragma once
#include "GameFramework/Actor.h"
#include <atomic>
#include "Tower.generated.h"

class UGeometryCollection;
class UGeometryCollectionComponent;

struct FTuning
{
	int32 Floors = 22;
	float BlastRadius = 700, ColumnCapacity = 1.3f, FailSpeed = 3, ElementStrength = 1.5e5f, ShardStrength = 6e4f;
	float BlastSpeed = 1400, MinImpactSpeed = 15, MissileSpeed = 14000, Gravity = 2.5f, CrackSpread = 0.95f, SnapAngle = 24;
	float HeliSpeed = 5000, HeliClimb = 3000, AimSpeed = 2.3f, SlowRate = 0.2f, Shake = 0, CameraFollow = 0, EscapeSpeed = 1200, SecondBlast = 1, Dust = 1, Volume = 0.8f, AutoSlow = 3, ChainResist = 5, Pierce = 0.6f, HeavyMax = 1, MovingMax = 2500, LaserSize = 1.6f, ClusterCount = 20, ClusterWide = 7500, ClusterSize = 0.8f, OrbitWide = 14000, MeltWide = 6500;
	void Load();
};

enum class EKind : uint8 { Foundation, Column, Slab, Panel, Roof }; // Roof=屋上に載る物（給水塔など）
enum class EForm : uint8 { None, Tank, Spire, Hut };
struct FElement
{
	EKind Kind; int32 Storey; FVector Center, Half; float Mass = 0;
	EForm Form = EForm::None;
	int32 Bone = INDEX_NONE; TArray<int32> Shards; TArray<int32> Links;
	float Damage = 0; bool bStanding = true; bool bReleased = false;
};

/** ビルの設計図。From階から上は、四方を InX・InY マスずつ引っ込める（左右対称なので重心は真ん中のまま） */
struct FDesign
{
	struct FTier { int32 From, InX, InY; };
	struct FOnRoof { EForm Form; FVector2D At; FVector Half; }; // 一番上の屋上に載せる
	int32 Floors = 22, BaysX = 4, BaysY = 4;
	FLinearColor Wall;
	int32 Style = 0; // 窓の模様。0=事務所 1=れんが 2=ガラス 3=縦の柱（1階はどれも店）
	TArray<FTier> Tiers;
	TArray<FOnRoof> Roof;
	bool bCornice = true; // 段の上端に張り出しを付ける
};

/** ビルの型。形と壊れ方の元データを1回だけ作り、同じ型のビル全部で使い回す。 */
UCLASS()
class UTowerType : public UObject
{
	GENERATED_BODY()
public:
	void Make(const FTuning& InTuning, const FDesign& InDesign);
	/** S階で引っ込めるマスの数 */
	FIntPoint Inset(int32 S) const;
	int32 NumColumns(int32 S = 0) const { const FIntPoint I = Inset(S); return (BaysX - 2 * I.X + 1) * (BaysY - 2 * I.Y + 1); }
	/** S階の、中心から壁までの長さ */
	FVector2D Half(int32 S) const { const FIntPoint I = Inset(S); return FVector2D(BaysX - 2 * I.X, BaysY - 2 * I.Y) * 250; }
	FVector2D HalfAt(double Z) const { return Half(FMath::Clamp(FMath::FloorToInt32(Z / 350), 0, Floors - 1)); }
	TArray<double> Above; // 壊れていないときの、S階から上の重さ

	UPROPERTY() TObjectPtr<UGeometryCollection> Collection;
	/** 外から見える面だけを1つにまとめた形。壊れていないビルはこれで描く */
	UPROPERTY() TObjectPtr<class UStaticMesh> Shell;
	int32 Floors = 22, BaysX = 4, BaysY = 4;
	/** 部材が多すぎて、細かい計算では上限を超えるビル */
	bool IsHuge() const { return Elements.Num() > 1600; }
	FDesign Design;
	TArray<FElement> Elements;
	TArray<FTransform3f> RestCS;

private:
	void MakeElements();
	void MakeCollection(const FTuning& Tuning);
};

/** 箱の部材（柱・床・外壁）でできたビル。崩れる物理はChaos、柱が支えきれるかの判定は自前。 */
UCLASS()
class ATower : public AActor
{
	GENERATED_BODY()
public:
	ATower();
	void Build(UTowerType* InType, const FTuning& InTuning);
	/** 壊れるまでの間、代わりに描く形を決める */
	void HideBehind(class UInstancedStaticMeshComponent* InShell, int32 InIndex);
	/** 壁の色合い（0〜5） */
	void Paint(int32 Shade);
	virtual void Tick(float Dt) override;

	/** 線分が最初に部材へ当たる位置（Tは0〜1）。座標はどれも世界座標 */
	bool Trace(const FVector& A, const FVector& B, float& OutT, bool bStandingOnly = false) const;
	/** これまでに外れた部材の数（崩れる音の大きさに使う） */
	int32 NumReleased() const;
	/** まだ立っている部材の割合（0〜1） */
	float StandingRatio() const;
	/** 崩れた部材の重さ（kg）。丸ごと倒れた上の階も数える。0.05秒おきに数え直す */
	double LostMass() const { return LostKg; }
	double FullMass() const { return Type->Above[0]; }
	/** まだ崩れている最中か */
	bool IsMoving() const { return bLight ? bMoving : IsBusy(); }
	/** 倒れる塊が途中で折れた回数 */
	int32 Snaps = 0;
	/** 部材が外れた場所（世界座標）。土煙を出したら空にする */
	TArray<FVector> DustAt;
	/** 外れた外壁（窓ガラス）の数。音に使う */
	int32 GlassBroken = 0;
	/** 倒れ始めた回数。増えたら、まわりで固まっている破片を動けるように戻す */
	int32 Topples = 0, SeenTopples = 0;
	bool bShot = false; // ミサイルが直接当たった
	/** Length>0 なら、CenterからDirへ伸びる長い形で壊す（レーザー） */
	void Blast(const FVector& Center, const FVector& Dir, float Push = 1, float Size = 1, float Length = 0);
	/** 高さZで、向きDirに沿った建物の奥行き */
	double Depth(const FVector& Dir, double Z) const;
	/** まだ立っている部分を、広さの同じ階ごとの箱にする（下から順、世界座標） */
	void StandBoxes(TArray<FBox>& Out, double Margin) const;
	/** このビルから倒れてきた塊が、隣のビルを押す。耐えきれなくなったら true（隣が倒れ始める） */
	bool PressOn(ATower& Other, float Dt);
	/** 次の PressOn で速さを測れるように、今の位置を覚える */
	void RememberPositions();
	/** 外側だけの形の裏で、本物も描く（初めて壊れるときに一瞬黒くならないように、起動直後に描く準備をさせる） */
	void Warm(bool bOn);
	/** 窓明かり（0=昼は消えている、1=夜）。崩れ始めると、部屋ごとにばらばらに消える */
	void SetLit(float Lit);
	bool HasFallen() const { return bFallen; }
	/** 固めた破片のうち、範囲に入っているものをまた動けるようにする */
	void Thaw(const FBox& Area);
	int32 NumFrozen() const { return Frozen->Num.load(); }
	/** 軽い崩れ方に切り替える（まだ倒れていないビルだけ） */
	void GoLight();
	bool IsLight() const { return bLight; }
	/** Delay秒後から、Core（光の柱）に近い側の窓の奥から焼け、Coreのほうへ傾きながら溶けて沈み、溜まりになって冷える。立っている部分が少なければ何もせず false */
	bool Melt(float Delay, const FVector& Core);
	/** 溶けている所（世界座標）。湯気と火の粉を出したら空にする */
	TArray<FVector> SteamAt;
	/** 本格的な計算で、いま崩れている最中か */
	bool IsBusy() const { return !bLight && (bFallen || bShoved || bShot) && (Age - LastBreak < 5 || Frozen->Moving.load() > 150); }
	int32 NumMoving() const { return bLight ? 0 : Frozen->Moving.load(); }
	/** 立っている部分の、てっぺんの高さ（世界座標） */
	double StandTop() const;
	/** 細かい計算で崩れているものが多すぎて、次は軽い崩れ方にすべきか。Spare=残しておく枠 */
	bool Crowded(int32 Spare = 0) const;
	static TArray<ATower*> All; // 街のビル全部
	static double CostLight, CostTick; // 確認用：軽い崩れ方と、ビル全体の処理にかかった時間（秒）
	/** そこで爆発したら、このビルに届くか */
	bool InReach(const FVector& Center) const;
	/** 足もとからの高さ Z での、横と奥行きの半分 */
	FVector2D HalfAt(double Z) const { return Type->HalfAt(Z); }
	float Height() const { return Type->Floors * 350.f; }
	void AddStatus(int32& Standing, int32& Free, int32& Active, int32& Total) const;
	bool IsTouched() const { return bTouched; }
	/** 確認用：最上階の動いた量・傾き・いまの状態 */
	FString Top() const;

private:
	struct FPending { int32 Delay; TFunction<void()> Run; };

	void ReadState();
	/** 代わりの形を消して、壊れる本物を見せる */
	void Reveal();
	TWeakObjectPtr<class UInstancedStaticMeshComponent> Shell; int32 ShellIndex = INDEX_NONE;
	/** いまの部材・かけらの位置（ビルから見た座標） */
	const TArray<FTransform3f>& Poses() const;

	// 軽い崩れ方（TowerLight.cpp）
	struct FChunk { FVector Pos, Rest = FVector::ZeroVector, Vel = FVector::ZeroVector, W = FVector::ZeroVector, Hinge = FVector::ZeroVector; FQuat Rot = FQuat::Identity; bool bHinge = false, bRest = false; double Still = 0, Age = 0; };
	struct FBit { FVector Vel = FVector::ZeroVector, Axis = FVector::UpVector; float Spin = 0, Life = 0; uint8 State = 0; FTransform3f From, To; }; // 0=ついている 1=飛ぶ 2=落ち着く 3=止まった
	void StepLight(double Dt);
	void StepMelt();
	void HeatUp(float Dt);
	struct FMelt { int32 e, s; FTransform3f Rest; float Edge, Drip, Reach, Bump; }; // Edge=外側の度合い Drip=垂れる長さ Reach=広がる遠さ
	TArray<FMelt> Melts;
	bool bMelt = false, bMeltDone = false; float MeltAge = 0, MeltTop = 0, MeltRate = 1, MeltLean = 0; FVector2D MeltDir = FVector2D::ZeroVector; // Top=溶け始めの高さ Rate=進む速さ Lean=傾く角度 Dir=傾く向き
	void LightBreak(const TArray<int32>& Release, const TArray<int32>& Upper);
	void LightTopple(int32 Storey, const FVector2D& Edge, const FVector2D& Dir, bool bHinge);
	void Free(int32 e, const FVector& Vel);
	void PushBits(const FVector& Center, const FVector& Dir, double Radius, double Speed, double Length);
	/** CenterからDirへLengthだけ伸びる線の上で、Pに一番近い点 */
	static FVector OnLine(const FVector& Center, const FVector& Dir, double Length, const FVector& P) { return Length > 0 ? Center + Dir * FMath::Clamp((P - Center) | Dir, 0.0, Length) : Center; }
	/** 爆発は撃った側へ少し吹き返し、レーザーは奥へ押す */
	static double Blow(double Length) { return Length > 0 ? 0.5 : -0.45; }
	bool bLight = false, bMoving = false;
	int32 LastCut = INDEX_NONE;
	TArray<FTransform3f> Pose;
	TArray<FChunk> Chunks;
	TArray<int32> InChunk;
	TArray<FBit> Bits;
	struct FFalling { int32 Bottom, Top; float Angle; };
	void Solve(float Dt);
	void SnapFalling();
	/** 部材が外れた場所と、窓の数を記録する（土煙と音に使う） */
	void Broke(const FElement& E, const FVector3f& Local) { DustAt.Add(GetActorLocation() + FVector(Local)); GlassBroken += E.Kind == EKind::Panel; }
	/** 切り離した塊を起こす。隣から崩されたビルでは、眠ったまま宙に残ることがある */
	void WakeSoon(const TArray<int32>& Upper, const FVector2D& Tip = FVector2D::ZeroVector);
	/** しばらく止まっている破片や塊を固めて、計算から外す */
	void Settle();
	/** Release=つながりから外す部材、Upper=残りから丸ごと切り離す上側の部材 */
	void Break(const TArray<int32>& Release, const TArray<int32>& Upper);

	UPROPERTY() TObjectPtr<UTowerType> Type;
	UPROPERTY() TObjectPtr<UGeometryCollectionComponent> Comp;
	FTuning Tuning;
	TArray<FElement> Elements;
	TArray<FPending> Pending;
	TArray<FFalling> Falling;
	float SolveTimer = 0;
	bool bTouched = false;
	bool bFallen = false;          // 一部でも倒れ始めた
	bool bShoved = false;          // 隣に押されて倒れた
	double LostKg = 0;
	float Lit = 0;
	float Load = 0;                // 隣から受けた力の積み重ね
	float WakeTimer = 0, SettleTimer = 0, Age = 0, LastBreak = 0;
	// 物理の計算側だけが触る（Num は表示用）
	struct FFrozen { TMap<int32, int32> Still; TSet<int32> Bones; std::atomic<int32> Num = 0, Moving = 0; };
	TSharedPtr<FFrozen, ESPMode::ThreadSafe> Frozen = MakeShared<FFrozen, ESPMode::ThreadSafe>();
	TArray<FVector3f> LastPos;
};
