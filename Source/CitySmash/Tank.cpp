#include "SmashGame.h"
#include "City.h"
#include "SmashSound.h"
#include "Components/PointLightComponent.h"

// 突撃戦車。ヘリから投下すると、狙ったビルを押しつぶして降り、立っているビルを自分で選んで次々に押し倒し、最後に自爆する。無人。形は TankModel.cpp。前が+X、足もとが原点。
static constexpr double Big = 3, Nose = 480 * Big, Wide = 330 * Big; // 空からも見える大きさにする。体当たりを調べる丸の中心と半径
static constexpr float DropTime = 1.7f, RunTime = 13, FuseTime = 1.2f, RingTime = 1.3f; // 降りるまで、走り続ける、自爆の前ぶれ、衝撃波が広がりきるまでの秒数
static constexpr int32 MaxRams = 12;

void ASmashPawn::DropTank(const FVector& From, const FVector& Dir)
{
	Drive = FDrive();
	FDrive& D = Drive;
	D.Stage = FDrive::EStage::Drop;
	FVector At; ATower* Which = nullptr;
	if (Pick(From, Dir, At, &Which) && Which && !Which->Kind().IsMark()) { At = Which->GetActorLocation(); } // ビルを狙ったら、その真上へ
	At.X = FMath::Clamp(At.X, -City::Wide - 1500, City::Wide + 1500);
	At.Y = FMath::Clamp(At.Y, City::Quay + 1500, City::RowY(City::Rows - 1) + 5000);
	At.Z = City::Ground(At.Y);
	const FVector Ahead = (At - From).GetSafeNormal2D();
	D.Pos = At; D.Yaw = Ahead.Rotation().Yaw + 180;
	D.Goal = NextGoal();
	if (D.Goal.IsValid()) { D.Yaw = (D.Goal->GetActorLocation() - At).Rotation().Yaw; } // 初めから、最初に突っ込むビルを向いて降りる
	D.Path[0] = From - FVector(0, 0, 250); D.Path[1] = From + Ahead * 5000 + FVector(0, 0, 1500);
	D.Path[2] = At - Ahead * 2500 + FVector(0, 0, FMath::Max(22000.0, (From.Z - At.Z) * 0.9)); D.Path[3] = At;
	D.Pos = D.Trail = D.Path[0];
	D.Size = 0.5f;
	PoseTank(D.Pos, FRotator(0, D.Yaw, 0).Quaternion(), D.Size);
	ShowTank(true);
	Board.bTank = true;
	Sound->Play(ESmash::Launch, Tuning.Volume * 0.5f);
	Sound->Play(ESmash::Fall, Tuning.Volume);
	UE_LOGF(LogTemp, Display, "SMASH tank drop t=%.2f at=(%.0f,%.0f) tower=%d", AutoTime, At.X, At.Y, Which != nullptr);
}

void ASmashPawn::ShowTank(bool bOn) { TankBody->SetActorHiddenInGame(!bOn); }

/** 走っている間にもう一度クリックした。すぐ自爆させる */
void ASmashPawn::BlowTank()
{
	if (Drive.Stage != FDrive::EStage::Run || Drive.Age < 0.4f) { return; } // 投下のクリックが2回続いただけで爆発しないように
	Drive.Stage = FDrive::EStage::Fuse; Drive.Age = FuseTime - 0.3f;
	UE_LOGF(LogTemp, Display, "SMASH tank trigger t=%.2f", AutoTime);
}

/** 戦車が触れているビルを押し倒す */
void ASmashPawn::Ram(const FVector& Next, const FVector& Way)
{
	const FVector Probe[] = { Next + Way * Nose + FVector(0, 0, 200), Next + FVector(0, 0, 200) };
	for (ATower* X : Towers)
	{
		if (FVector::DistSquared2D(X->GetActorLocation(), Next) > FMath::Square(9000.0)) { continue; }
		TArray<FBox> Boxes; X->StandBoxes(Boxes, 0);
		for (const FBox& B : Boxes)
		{
			const FVector* Hit = nullptr;
			for (const FVector& P : Probe) { if (B.ComputeSquaredDistanceToPoint(P) < Wide * Wide) { Hit = &P; break; } }
			if (!Hit) { continue; }
			const bool bWhole = X->IsWhole();
			const FVector At = B.GetClosestPointTo(*Hit);
			if (!X->Bump(At, Way)) { break; } // さっき押したばかり
			X->bShot = true; // 「巻き込み」には数えない
			Drive.Drag = FMath::Min(Drive.Drag, bWhole ? 0.55 : 0.75);
			Drive.RockVel.X -= bWhole ? 26 : 9; // 前へつんのめる
			if (bWhole)
			{
				Announce(FString::Printf(TEXT("体当たり！　%d 棟目"), ++Drive.Rams));
				UE_LOGF(LogTemp, Display, "SMASH ram t=%.2f at=(%.0f,%.0f) speed=%.0f floors=%.0f", AutoTime, At.X, At.Y, Drive.Speed, X->Height() / 350);
				Sound->Play(ESmash::Thud, Tuning.Volume * Loud(At));
				Sound->Play(ESmash::Crunch, Tuning.Volume * 0.7f * Loud(At));
				for (int32 i = 0; i < 26; ++i) { Dust.Spark(At, (FMath::VRand() - Way * 0.7 + FVector(0, 0, 0.5)) * FMath::FRandRange(1500.f, 5000.f), 0.8f); }
			}
			Street.Kick(At, 2000, 2600);
			for (int32 i = 0; i < (bWhole ? 8 : 3); ++i)
			{
				const FVector Side = (FVector::UpVector ^ Way) * (i % 2 ? 1 : -1);
				Dust.Add(At + FMath::VRand() * 400, Side * FMath::FRandRange(500.f, 1900.f) - Way * 200 + FVector(0, 0, FMath::FRandRange(50.f, 600.f)), 600, FMath::FRandRange(900.f, 1600.f), 3.2f, 0.6f * Tuning.Dust);
			}
			break;
		}
	}
}

/** 押し倒せるだけ立っているか */
static bool CanRam(const ATower* X) { return X->IsWhole() && X->StandingRatio() > 0.5f; }

/** 次に突っ込むビル。近くて、あまり曲がらずに行けて、ヘリからよく見える所を選ぶ */
ATower* ASmashPawn::NextGoal() const
{
	const FVector Fwd = FRotator(0, Drive.Yaw, 0).Vector(), Eye = GetActorLocation(), Away = (Drive.Pos - Eye).GetSafeNormal2D();
	ATower* Best = nullptr; double Least = 60000;
	for (ATower* X : Towers)
	{
		if (!CanRam(X) || X == Drive.Lost) { continue; }
		const FVector To = X->GetActorLocation() - Drive.Pos;
		const double Off = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(To.GetSafeNormal2D() | Fwd, -1.0, 1.0)));
		if (To.Size2D() < 900) { continue; } // 降りる時に押しつぶすビル
		// 奥へ走ると手前のビルに隠れるので、手前か横へ。画面に映らない所へは、ほかに無いときだけ
		const FVector See = GetActorRotation().UnrotateVector(X->GetActorLocation() + FVector(0, 0, 1000) - Eye);
		const bool bSeen = See.X > 0 && FMath::Abs(See.Y) < See.X * 0.42 && See.Z > See.X * -0.21;
		const double Hide = 1 + 1.2 * FMath::Max(0.0, To.GetSafeNormal2D() | Away) + (bSeen ? 0 : 5);
		const double Cost = To.Size2D() * Hide * (1 + Off / 60) * (X->Kind().IsMark() ? 0.6 : 1); // 目玉の建物は優先する
		if (Cost < Least) { Least = Cost; Best = X; }
	}
	return Best;
}

/** 投下の弧に沿って降りる。途中のビルは、上から押しつぶす */
void ASmashPawn::FallTank(float Dt)
{
	FDrive& D = Drive;
	const double T = FMath::Min(1.f, D.Age / DropTime), U = 1 - T;
	const FVector Was = D.Pos;
	D.Pos = D.Path[0] * U * U * U + D.Path[1] * 3 * U * U * T + D.Path[2] * 3 * U * T * T + D.Path[3] * T * T * T;
	D.Size = FMath::Lerp(0.5, Big, FMath::SmoothStep(0.0, 0.7, T)); // 離れるほど大きくする。近くで画面をふさがず、遠くでも見える
	D.Hull = FRotator(-14 * FMath::Sin(T * PI), D.Yaw, 0).Quaternion();
	for (const FVector Step = (D.Pos - D.Trail).GetSafeNormal() * 420; FVector::Dist(D.Pos, D.Trail) > 420; )
	{
		D.Trail += Step;
		Dust.Add(D.Trail + FVector(0, 0, 300 * D.Size), FMath::VRand() * 80, 200 * D.Size, 260, 1.6f, 0.7f, 1.2f, 0.12f);
	}
	for (ATower* X : Towers)
	{
		const FVector Base = X->GetActorLocation();
		if (X == D.Lost || !X->IsWhole() || X->Kind().IsMark() || FVector::DistXY(Base, D.Path[3]) > 900 || D.Pos.Z > Base.Z + X->Height() + 400) { continue; }
		D.Lost = X; // 押しつぶすのは1回だけ。この後の狙いからも外す
		if (!X->IsBusy()) { X->GoLight(); }
		X->bShot = true;
		X->Thaw(FBox::BuildAABB(Base, FVector(3000, 3000, 20000)));
		X->Blast(Base + FVector(0, 0, X->Height()), FVector(0, 0, -1), 1.3f, 1.5f, X->Height());
	}
	if (T < 1) { return; }

	D.Stage = FDrive::EStage::Run; D.Age = 0; D.Trail = D.Pos;
	D.RockVel.X = -60;
	Announce(TEXT("突撃！　もう一度クリックで自爆"));
	Sound->Play(ESmash::Thud, Tuning.Volume); Sound->Play(ESmash::Boom, Tuning.Volume * 0.6f, 3000);
	Street.Kick(D.Pos, 4200, 2600);
	DustRing(D.Pos, 900, 2600, 24);
	for (int32 i = 0; i < 40; ++i) { Dust.Spark(D.Pos + FVector(0, 0, 300), (FMath::VRand() + FVector(0, 0, 0.6)) * FMath::FRandRange(2000.f, 6000.f), 1); }
	UE_LOGF(LogTemp, Display, "SMASH tank land t=%.2f fell=%.0f", AutoTime, FVector::Dist(Was, D.Pos));
}

void ASmashPawn::RunTank(float Dt)
{
	FDrive& D = Drive;
	auto Ease = [Dt](double& Now, double Want, double Rate) { Now += (Want - Now) * (1 - FMath::Exp(-Rate * Dt)); };
	D.Chase += Dt;
	if (D.Chase > 4) { D.Lost = D.Goal; } // たどり着けないビルは諦める
	if (!D.Goal.IsValid() || !CanRam(D.Goal.Get()) || D.Chase > 4) { D.Goal = NextGoal(); D.Chase = 0; }

	// 狙ったビルへ向かって走る。大きく曲がるときは、ほとんど止まって向きを変える（走りながらだと、まわりを回り続けてしまう）
	const double Off = D.Goal.IsValid() ? FMath::FindDeltaAngleDegrees(D.Yaw, (D.Goal->GetActorLocation() - D.Pos).Rotation().Yaw) : 0;
	Ease(D.Turn, FMath::Clamp(Off * 4, -1.0 * Tuning.TankTurn, 1.0 * Tuning.TankTurn), 8);
	D.Yaw = FRotator::NormalizeAxis(D.Yaw + D.Turn * Dt);
	Ease(D.Speed, Tuning.TankSpeed * FMath::GetMappedRangeValueClamped(FVector2D(20, 65), FVector2D(1, 0.05), FMath::Abs(Off)), FMath::Abs(Off) > 40 ? 7 : 3);
	Ease(D.Drag, 1, 2.2);
	const FVector Fwd = FRotator(0, D.Yaw, 0).Vector(), Side = FVector::UpVector ^ Fwd, Vel = Fwd * D.Speed * D.Drag;
	FVector Next = D.Pos + Vel * Dt;
	Next.X = FMath::Clamp(Next.X, -City::Wide - 1500, City::Wide + 1500);
	Next.Y = FMath::Clamp(Next.Y, City::Quay + 1500, City::RowY(City::Rows - 1) + 5000);
	Ram(Next, Fwd);
	D.Pos.X = Next.X; D.Pos.Y = Next.Y;

	// 坂と瓦礫に合わせて、車体を上げ下げして傾ける
	auto Floor = [&](const FVector& O) { const FVector P = D.Pos + O; return City::Ground(P.Y) + 12 + FMath::Min(City::Rubble(P.X, P.Y) * 0.7, 900.0); };
	const double Lx = 380 * Big, Ly = 250 * Big;
	const double F = Floor(Fwd * Lx), B = Floor(Fwd * -Lx), L = Floor(Side * -Ly), R = Floor(Side * Ly);
	Ease(D.Pos.Z, FMath::Max(Floor(FVector::ZeroVector), (F + B + L + R) / 4), 9);
	const FVector Up = FVector((B - F) / (2 * Lx), (L - R) / (2 * Ly), 1).GetSafeNormal();
	D.Lie = FQuat::Slerp(D.Lie, FQuat::FindBetweenNormals(FVector::UpVector, Up), 1 - FMath::Exp(-6 * Dt)).GetNormalized();
	D.Hull = FRotator(0, D.Yaw, 0).Quaternion() * D.Lie;

	// 排気の煙と、後ろの砂ぼこり。通り道の車や木は、はね飛ばす
	if (FVector::Dist2D(D.Pos, D.Trail) > 500)
	{
		D.Trail = D.Pos;
		Street.Kick(D.Pos + Fwd * Nose, 1700, 2300);
		for (int32 k : { -1, 1 })
		{
			Dust.Add(D.Pos - Fwd * 430 * Big + Side * k * 250 * Big + FVector(0, 0, 100), Fwd * -300 + FMath::VRand() * 300 + FVector(0, 0, FMath::FRandRange(300.f, 1500.f)), 600, FMath::FRandRange(1100.f, 1900.f), 4, 0.6f * Tuning.Dust); // 屋根の上まで昇って、走った跡が分かる
			Dust.Add(D.Pos + D.Hull.RotateVector(FVector(-600, k * 216, 398) * Big), Vel * 0.3 + FVector(0, 0, 900), 260, FMath::FRandRange(400.f, 700.f), 1.1f, 0.9f, 0.45f, FMath::FRandRange(0.4f, 0.8f));
		}
	}
	D.Rumble -= Dt;
	if (D.Rumble < 0) { D.Rumble = 1; Sound->Play(ESmash::Rumble, Tuning.Volume * 0.6f * Loud(D.Pos)); }

	if (D.Stage == FDrive::EStage::Run && (D.Age > RunTime || D.Rams >= MaxRams || (!D.Goal.IsValid() && D.Age > 1))) { D.Stage = FDrive::EStage::Fuse; D.Age = 0; }
	if (D.Stage != FDrive::EStage::Fuse) { return; }
	// 自爆の前ぶれ。砲身の光が速く点滅し、火花を吹く
	const float K = D.Age / FuseTime;
	D.Kick = 0.5 + 0.5 * FMath::Sin(D.Age * D.Age * 60);
	for (int32 i = 0; i < 2 + 4 * K; ++i) { Dust.Spark(D.Pos + FVector(0, 0, 330 * Big) + FMath::VRand() * 300, (FMath::VRand() + FVector(0, 0, 1)) * FMath::FRandRange(1500.f, 4500.f), 0.6f); }
	if (K >= 1) { BurstTank(); }
}

/** 自爆。衛星からの一撃の衝撃波と同じ壊し方で、まわりのビルを外へ倒す */
void ASmashPawn::BurstTank()
{
	FDrive& D = Drive;
	D.Stage = FDrive::EStage::Burst; D.Age = 0;
	D.Hot = D.Pos + FVector(0, 0, 700);
	ShowTank(false);
	for (ATower* X : Towers) { if (FVector::DistXY(X->GetActorLocation(), D.Pos) < Tuning.TankBoom) { D.Ahead.Add(X); } }
	Announce(TEXT("自爆！"));
	UE_LOGF(LogTemp, Display, "SMASH tank burst t=%.2f rams=%d near=%d", AutoTime, D.Rams, D.Ahead.Num());
	// まわりを照らす光。画面全体は光らせない
	AActor* Lamp = GetWorld()->SpawnActor<AActor>();
	UPointLightComponent* L = NewObject<UPointLightComponent>(Lamp);
	Lamp->SetRootComponent(L);
	L->SetMobility(EComponentMobility::Movable);
	L->bUseInverseSquaredFalloff = false;
	L->LightFalloffExponent = 3;
	L->SetIntensity(14); L->SetAttenuationRadius(12000); L->SetLightColor(FLinearColor(1, 0.52f, 0.2f)); L->SetCastShadows(false);
	L->RegisterComponent();
	Lamp->SetActorLocation(D.Pos + FVector(0, 0, 4000));
	Flashes.Add({ Lamp, 0, 14, 2.2f });
	Replay.AddProp(Lamp);
	Explode(D.Hot, 2);
	Sound->Play(ESmash::Boom, Tuning.Volume, 16000); Sound->Play(ESmash::Thud, Tuning.Volume); Sound->Play(ESmash::Rumble, Tuning.Volume);
	for (int32 i = 0; i < 90; ++i) { Dust.Spark(D.Hot, (FMath::VRand() + FVector(0, 0, 0.5)) * FMath::FRandRange(4000.f, 13000.f), 1.6f); }
}

void ASmashPawn::SpreadBurst(float Dt)
{
	FDrive& D = Drive;
	// 火の玉がふくらみながら昇り、きのこの形の煙になる
	for (D.Puff += Dt * 90; D.Puff > 1 && D.Age < 0.75f; --D.Puff)
	{
		const double H = 700 + 9500 * FMath::Sqrt(D.Age / 0.75f) * FMath::FRand(), Out = D.Age > 0.4f && H > 6000 ? 2600 : 1100;
		const FVector V = FMath::VRand();
		Dust.Add(D.Pos + FVector(0, 0, H) + V * Out * 0.6, V * Out + FVector(0, 0, 900), 1300, FMath::FRandRange(1500.f, 2600.f), 3.4f, 1, 0.33f, FMath::FRandRange(0.6f, 1.0f));
	}
	const float Before = D.Ring;
	D.Ring = Tuning.TankBoom * FMath::Min(1.f, FMath::Pow(D.Age / RingTime, 0.7f));
	for (int32 k = D.Ahead.Num() - 1; k >= 0; --k)
	{
		ATower* X = D.Ahead[k].Get();
		if (X && FVector::DistXY(X->GetActorLocation(), D.Pos) > D.Ring) { continue; }
		D.Ahead.RemoveAtSwap(k);
		if (X) { PushOver(X, D.Pos, Tuning.TankBoom, 2400); }
	}
	if (D.Ring > Before)
	{
		DustRing(D.Pos, Before, D.Ring, FMath::Min(24, FMath::CeilToInt32((D.Ring - Before) / 90)));
		Street.Kick(D.Pos, D.Ring, 3000);
	}
	if (D.Age > RingTime + 0.2f) { D.Stage = FDrive::EStage::None; Board.bTank = false; Board.Settle(); }
}

void ASmashPawn::UpdateTank(float Dt)
{
	FDrive& D = Drive;
	if (D.Stage == FDrive::EStage::None) { return; }
	D.Age += Dt;
	if (D.Stage == FDrive::EStage::Burst) { SpreadBurst(Dt); return; }
	if (D.Stage == FDrive::EStage::Drop) { FallTank(Dt); } else { RunTank(Dt); }
	// 車体のばね。ぶつかると前へつんのめる
	D.RockVel += (D.Rock * -70 - D.RockVel * 7) * Dt;
	D.Rock += D.RockVel * Dt;
	D.Rock.X = FMath::Clamp(D.Rock.X, -4.0, 4.0);
	PoseTank(D.Pos, D.Hull, D.Size);
}
