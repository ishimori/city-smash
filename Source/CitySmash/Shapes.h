#pragma once
#include "CoreMinimal.h"

class UStaticMesh;

/** 色の付いた形をコードで組み立て、1つのメッシュにする。色のアルファはつや（1でガラスのよう）。2を足すと、夜に光る所になる。前が+X、上が+Z。 */
class FShape
{
public:
	using FColorAt = TFunction<FLinearColor(const FVector& P, const FVector& N)>;
	/** 胴体の輪切り。XとYZの中心、横と縦の半径 */
	struct FRing { double X, Z, HalfY, HalfZ, Y = 0; };

	/** 輪切りをなめらかにつないだ胴体。Square=2でだ円、大きいほど角ばる */
	void Body(const TArray<FRing>& Rings, const FColorAt& Color, int32 Sides = 24, int32 Steps = 4, double Square = 2);
	/** 丸い棒。先の太さを変えられる */
	void Tube(const FVector& A, const FVector& B, double R, const FLinearColor& Color, double R2 = -1, int32 Sides = 10);
	/** 羽根。根もと A から先 B へ、Chord の向きに幅を持つ */
	void Wing(const FVector& A, const FVector& B, const FVector& Chord, double WidthA, double WidthB, double Thick, const FLinearColor& Color);
	void Box(const FVector& Center, const FVector& Half, const FLinearColor& Color);
	/** 平らな多角形を1枚。模様の座標も付けられる */
	void Face(const TArray<FVector>& P, const FVector& N, const TArray<FVector2f>& UV, const FLinearColor& Color);
	UStaticMesh* Make(UObject* Outer, const TCHAR* Material = TEXT("/Game/M_Paint.M_Paint")) const;

private:
	struct FVert { FVector P, N; FLinearColor C; FVector2f UV = FVector2f::ZeroVector; };
	void Quad(const FVert& A, const FVert& B, const FVert& C, const FVert& D);
	void Tri(const FVert& A, const FVert& B, const FVert& C);
	TArray<FVert> V; // 3つで1枚の三角形
};
