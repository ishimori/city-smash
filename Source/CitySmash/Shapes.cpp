#include "Shapes.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"

void FShape::Tri(const FVert& A, const FVert& B, const FVert& C)
{
	const FVector G = FVector::CrossProduct(B.P - A.P, C.P - A.P);
	if (G.SizeSquared() < 1e-6) { return; }
	// 表の向きを法線に合わせる
	const bool bFlip = (G | (A.N + B.N + C.N)) > 0;
	V.Add(A); V.Add(bFlip ? C : B); V.Add(bFlip ? B : C);
}

void FShape::Quad(const FVert& A, const FVert& B, const FVert& C, const FVert& D) { Tri(A, B, C); Tri(A, C, D); }

void FShape::Body(const TArray<FRing>& R, const FColorAt& Color, int32 Sides, int32 Steps, double Square)
{
	TArray<FRing> Fine;
	auto Mix = [](double A, double B, double C, double D, double T) { return FMath::CubicInterp(B, (C - A) * 0.5, C, (D - B) * 0.5, T); };
	for (int32 i = 0; i + 1 < R.Num(); ++i)
	{
		const FRing &A = R[FMath::Max(i - 1, 0)], &B = R[i], &C = R[i + 1], &D = R[FMath::Min(i + 2, R.Num() - 1)];
		for (int32 k = 0; k < Steps; ++k)
		{
			const double T = (double)k / Steps;
			Fine.Add({ FMath::Lerp(B.X, C.X, T), Mix(A.Z, B.Z, C.Z, D.Z, T), FMath::Max(0.5, Mix(A.HalfY, B.HalfY, C.HalfY, D.HalfY, T)), FMath::Max(0.5, Mix(A.HalfZ, B.HalfZ, C.HalfZ, D.HalfZ, T)), Mix(A.Y, B.Y, C.Y, D.Y, T) });
		}
	}
	Fine.Add(R.Last());
	auto At = [&](int32 i, int32 j)
	{
		const FRing& Q = Fine[FMath::Clamp(i, 0, Fine.Num() - 1)];
		const double A = 2 * PI * j / Sides, C = FMath::Cos(A), S = FMath::Sin(A), E = 2 / Square;
		return FVector(Q.X, Q.Y + Q.HalfY * FMath::Sign(C) * FMath::Pow(FMath::Abs(C), E), Q.Z + Q.HalfZ * FMath::Sign(S) * FMath::Pow(FMath::Abs(S), E));
	};
	auto Normal = [&](int32 i, int32 j)
	{
		const FRing& Q = Fine[i];
		FVector N = FVector::CrossProduct(At(i + 1, j) - At(i - 1, j), At(i, j + 1) - At(i, j - 1)).GetSafeNormal();
		if ((N | (At(i, j) - FVector(Q.X, Q.Y, Q.Z))) < 0) { N = -N; }
		return N;
	};
	for (int32 i = 0; i + 1 < Fine.Num(); ++i) for (int32 j = 0; j < Sides; ++j)
	{
		FVert Q[4] = { { At(i, j), Normal(i, j) }, { At(i + 1, j), Normal(i + 1, j) }, { At(i + 1, j + 1), Normal(i + 1, j + 1) }, { At(i, j + 1), Normal(i, j + 1) } };
		const FLinearColor C = Color((Q[0].P + Q[1].P + Q[2].P + Q[3].P) / 4, (Q[0].N + Q[1].N + Q[2].N + Q[3].N).GetSafeNormal());
		for (FVert& X : Q) { X.C = C; }
		Quad(Q[0], Q[1], Q[2], Q[3]);
	}
	// 両端のふた
	for (int32 End : { 0, Fine.Num() - 1 })
	{
		const FRing& Q = Fine[End];
		const FVector N(End == 0 ? FMath::Sign(Fine[0].X - Fine.Last().X) : FMath::Sign(Fine.Last().X - Fine[0].X), 0, 0);
		const FVector Mid(Q.X, Q.Y, Q.Z);
		const FLinearColor C = Color(Mid, N);
		for (int32 j = 0; j < Sides; ++j) { Tri({ Mid, N, C }, { At(End, j), N, C }, { At(End, j + 1), N, C }); }
	}
}

void FShape::Tube(const FVector& A, const FVector& B, double R, const FLinearColor& Color, double R2, int32 Sides)
{
	if (R2 < 0) { R2 = R; }
	const FVector D = (B - A).GetSafeNormal();
	FVector U, W; D.FindBestAxisVectors(U, W);
	auto Dir = [&](int32 j) { const double T = 2 * PI * j / Sides; return U * FMath::Cos(T) + W * FMath::Sin(T); };
	for (int32 j = 0; j < Sides; ++j)
	{
		const FVector N0 = Dir(j), N1 = Dir(j + 1);
		Quad({ A + N0 * R, N0, Color }, { B + N0 * R2, N0, Color }, { B + N1 * R2, N1, Color }, { A + N1 * R, N1, Color });
		Tri({ A, -D, Color }, { A + N0 * R, -D, Color }, { A + N1 * R, -D, Color });
		Tri({ B, D, Color }, { B + N0 * R2, D, Color }, { B + N1 * R2, D, Color });
	}
}

void FShape::Wing(const FVector& A, const FVector& B, const FVector& Chord, double WidthA, double WidthB, double Thick, const FLinearColor& Color)
{
	const FVector C = Chord.GetSafeNormal(), T = FVector::CrossProduct((B - A).GetSafeNormal(), C).GetSafeNormal() * Thick / 2;
	const FVector P[8] = { A - C * WidthA / 2 - T, A + C * WidthA / 2 - T, A + C * WidthA / 2 + T, A - C * WidthA / 2 + T,
		B - C * WidthB / 2 - T, B + C * WidthB / 2 - T, B + C * WidthB / 2 + T, B - C * WidthB / 2 + T };
	const FVector Mid = (A + B) / 2;
	static const int32 F[6][4] = { { 0, 1, 2, 3 }, { 4, 5, 6, 7 }, { 0, 1, 5, 4 }, { 1, 2, 6, 5 }, { 2, 3, 7, 6 }, { 3, 0, 4, 7 } };
	for (const auto& Q : F)
	{
		FVector N = FVector::CrossProduct(P[Q[1]] - P[Q[0]], P[Q[3]] - P[Q[0]]).GetSafeNormal();
		if ((N | ((P[Q[0]] + P[Q[2]]) / 2 - Mid)) < 0) { N = -N; }
		Quad({ P[Q[0]], N, Color }, { P[Q[1]], N, Color }, { P[Q[2]], N, Color }, { P[Q[3]], N, Color });
	}
}

void FShape::Box(const FVector& Center, const FVector& Half, const FLinearColor& Color)
{
	Wing(Center - FVector(0, 0, Half.Z), Center + FVector(0, 0, Half.Z), FVector::ForwardVector, Half.X * 2, Half.X * 2, Half.Y * 2, Color);
}

void FShape::Face(const TArray<FVector>& P, const FVector& N, const TArray<FVector2f>& UV, const FLinearColor& Color)
{
	for (int32 k = 1; k + 1 < P.Num(); ++k) { Tri({ P[0], N, Color, UV[0] }, { P[k], N, Color, UV[k] }, { P[k + 1], N, Color, UV[k + 1] }); }
}

UStaticMesh* FShape::Make(UObject* Outer, const TCHAR* Material) const
{
	FMeshDescription D;
	FStaticMeshAttributes At(D);
	At.Register();
	const FPolygonGroupID Group = D.CreatePolygonGroup();
	At.GetPolygonGroupMaterialSlotNames()[Group] = TEXT("Paint");
	auto Pos = At.GetVertexPositions();
	auto Normals = At.GetVertexInstanceNormals();
	auto Tangents = At.GetVertexInstanceTangents();
	auto Signs = At.GetVertexInstanceBinormalSigns();
	auto Colors = At.GetVertexInstanceColors();
	auto UVs = At.GetVertexInstanceUVs();
	for (int32 i = 0; i + 2 < V.Num(); i += 3)
	{
		FVertexInstanceID Ids[3];
		for (int32 k = 0; k < 3; ++k)
		{
			const FVert& X = V[i + k];
			const FVertexID Id = D.CreateVertex();
			Pos[Id] = FVector3f(X.P);
			Ids[k] = D.CreateVertexInstance(Id);
			FVector T, B; X.N.FindBestAxisVectors(T, B);
			Normals[Ids[k]] = FVector3f(X.N); Tangents[Ids[k]] = FVector3f(T); Signs[Ids[k]] = 1;
			const bool bGlow = X.C.A > 1.5f; // 夜に光る所は、模様の座標を1にして素材へ伝える
			Colors[Ids[k]] = FVector4f(X.C.R, X.C.G, X.C.B, bGlow ? X.C.A - 2 : X.C.A);
			UVs.Set(Ids[k], 0, bGlow ? FVector2f(1, 0) : X.UV);
		}
		D.CreateTriangle(Group, Ids);
	}
	UStaticMesh* M = NewObject<UStaticMesh>(Outer);
	M->GetStaticMaterials().Add(FStaticMaterial(LoadObject<UMaterialInterface>(nullptr, Material), TEXT("Paint"), TEXT("Paint")));
	UStaticMesh::FBuildMeshDescriptionsParams Params;
	Params.bFastBuild = true;
	Params.bCommitMeshDescription = false;
	Params.bMarkPackageDirty = false;
	Params.PerLODOverrides.AddDefaulted_GetRef().bUseFullPrecisionUVs = true;
	M->BuildFromMeshDescriptions({ &D }, Params);
	return M;
}
