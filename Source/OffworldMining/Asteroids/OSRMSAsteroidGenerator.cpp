#include "OSRMSAsteroidGenerator.h"
#include "OSRMSAsteroidFieldSettings.h"
#include "Math/RandomStream.h"

DEFINE_LOG_CATEGORY_STATIC(LogOSRMSAsteroidGen, Log, All);

namespace
{
	double EffectiveCellSize(const UOSRMSAsteroidFieldSettings& S)
	{
		return FMath::Max(S.CellSizeMeters, S.MaxDiameterMeters * 1.05);
	}

	int32 ResourceIndexForClass(EOSRMSAsteroidClass Class)
	{
		switch (Class)
		{
		case EOSRMSAsteroidClass::Copper: return int32(EOSRMSResource::CopperOre);
		case EOSRMSAsteroidClass::Carbon: return int32(EOSRMSResource::Carbon);
		default: return int32(EOSRMSResource::IronOre);
		}
	}
}

int64 FOSRMSAsteroidGenerator::MakeId(const FIntVector& Cell, int32 Index)
{
	const int64 Bias = 131072;
	const int64 Max = (int64(1) << 18) - 1;
	const int64 X = FMath::Clamp<int64>(int64(Cell.X) + Bias, 0, Max);
	const int64 Y = FMath::Clamp<int64>(int64(Cell.Y) + Bias, 0, Max);
	const int64 Z = FMath::Clamp<int64>(int64(Cell.Z) + Bias, 0, Max);
	return (X << 44) | (Y << 26) | (Z << 8) | int64(Index & 0xFF);
}

FOSRMSBlockComposition FOSRMSAsteroidGenerator::MakeComposition(EOSRMSAsteroidClass Class, int32 MainPercent)
{
	int32 Base[OSRMSVoxelConstants::ResourceCount];
	FOSRMSBlockComposition().GetAmounts(Base);

	const int32 Main = ResourceIndexForClass(Class);
	const int32 MainValue = FMath::Clamp(MainPercent, 0, 100);

	int32 OtherSum = 0;
	for (int32 i = 0; i < OSRMSVoxelConstants::ResourceCount; ++i)
	{
		if (i != Main) { OtherSum += Base[i]; }
	}

	int32 A[OSRMSVoxelConstants::ResourceCount];
	int32 Sum = 0;
	for (int32 i = 0; i < OSRMSVoxelConstants::ResourceCount; ++i)
	{
		A[i] = (i == Main) ? MainValue : (OtherSum > 0 ? (Base[i] * (100 - MainValue)) / OtherSum : 0);
		Sum += A[i];
	}
	A[int32(EOSRMSResource::Rock)] += 100 - Sum;

	FOSRMSBlockComposition R;
	R.Rock = uint8(A[int32(EOSRMSResource::Rock)]);
	R.IronOre = uint8(A[int32(EOSRMSResource::IronOre)]);
	R.Carbon = uint8(A[int32(EOSRMSResource::Carbon)]);
	R.CopperOre = uint8(A[int32(EOSRMSResource::CopperOre)]);
	R.Uranium = uint8(A[int32(EOSRMSResource::Uranium)]);
	R.SilicateRock = uint8(A[int32(EOSRMSResource::SilicateRock)]);
	R.NickelMaterial = uint8(A[int32(EOSRMSResource::NickelMaterial)]);
	R.TitaniumMinerals = uint8(A[int32(EOSRMSResource::TitaniumMinerals)]);
	R.HydratedMinerals = uint8(A[int32(EOSRMSResource::HydratedMinerals)]);
	return R;
}

void FOSRMSAsteroidGenerator::GenerateCell(const UOSRMSAsteroidFieldSettings& S, const FIntVector& Cell, TArray<FOSRMSAsteroidInfo>& Out)
{
	const double CellSize = EffectiveCellSize(S);
	const double MinD = FMath::Max(S.MinDiameterMeters, 1.0);
	const double MaxD = FMath::Max(S.MaxDiameterMeters, MinD * 1.01);
	const double Exponent = FMath::Max(S.SizeExponent, 0.1);

	uint32 Hash = GetTypeHash(S.Seed);
	Hash = HashCombine(Hash, GetTypeHash(Cell.X));
	Hash = HashCombine(Hash, GetTypeHash(Cell.Y));
	Hash = HashCombine(Hash, GetTypeHash(Cell.Z));
	FRandomStream Stream(static_cast<int32>(Hash));

	const double Expected = FMath::Clamp(S.AsteroidsPerCell, 0.0, 16.0);
	int32 Count = FMath::FloorToInt(Expected);
	if (Stream.FRand() < Expected - Count) { ++Count; }

	float TotalWeight = 0.0f;
	for (const FOSRMSAsteroidClassSetting& C : S.ClassSettings) { TotalWeight += C.Weight; }
	if (Count <= 0 || TotalWeight <= 0.0f) { return; }

	struct FCandidate
	{
		double Diameter = 0.0;
		EOSRMSAsteroidClass Class = EOSRMSAsteroidClass::Iron;
		int32 MainPercent = 0;
		int32 Seed = 0;
	};

	const double Tail = FMath::Pow(MinD / MaxD, Exponent);
	TArray<FCandidate> Candidates;
	for (int32 i = 0; i < Count; ++i)
	{
		FCandidate C;
		const double U = Stream.FRand();
		C.Diameter = MinD / FMath::Pow(1.0 - U * (1.0 - Tail), 1.0 / Exponent);

		float Pick = Stream.FRand() * TotalWeight;
		const FOSRMSAsteroidClassSetting* Chosen = &S.ClassSettings.Last();
		for (const FOSRMSAsteroidClassSetting& CS : S.ClassSettings)
		{
			if (Pick < CS.Weight) { Chosen = &CS; break; }
			Pick -= CS.Weight;
		}
		C.Class = Chosen->Class;
		C.MainPercent = Stream.RandRange(FMath::Min(Chosen->MainMinPercent, Chosen->MainMaxPercent), FMath::Max(Chosen->MainMinPercent, Chosen->MainMaxPercent));
		C.Seed = Stream.RandHelper(MAX_int32);
		Candidates.Add(C);
	}

	// Largest first, so the placement order is fixed.
	Candidates.Sort([](const FCandidate& A, const FCandidate& B) { return A.Diameter > B.Diameter; });

	const FVector CellOrigin(Cell.X * CellSize, Cell.Y * CellSize, Cell.Z * CellSize);
	const double StarterExclusion = S.StarterRadiusMeters * (1.0 + S.StarterShapeAmplitude) + S.StarterMarginMeters;

	TArray<FOSRMSAsteroidInfo> Placed;
	for (int32 i = 0; i < Candidates.Num(); ++i)
	{
		const FCandidate& C = Candidates[i];
		const double R = C.Diameter * 0.5;
		const double Free = FMath::Max(CellSize - 2.0 * R, 0.0);

		for (int32 Attempt = 0; Attempt < 20; ++Attempt)
		{
			const FVector Pos = CellOrigin + FVector(R + Stream.FRand() * Free, R + Stream.FRand() * Free, R + Stream.FRand() * Free);

			if (Pos.Size() < StarterExclusion + R) { continue; }

			bool bOverlap = false;
			for (const FOSRMSAsteroidInfo& P : Placed)
			{
				if (FVector::Dist(P.PositionMeters, Pos) < P.RadiusMeters() + R + S.AsteroidSpacingMeters) { bOverlap = true; break; }
			}
			if (bOverlap) { continue; }

			FOSRMSAsteroidInfo Info;
			Info.Id = MakeId(Cell, i);
			Info.PositionMeters = Pos;
			Info.DiameterMeters = C.Diameter;
			Info.Class = C.Class;
			Info.Seed = C.Seed;
			Info.MainPercent = C.MainPercent;
			Info.Composition = MakeComposition(C.Class, C.MainPercent);
			Placed.Add(Info);
			break;
		}
	}
	Out.Append(Placed);
}

void FOSRMSAsteroidGenerator::GenerateBlock(const UOSRMSAsteroidFieldSettings& S, const FIntVector& MinCell, const FIntVector& MaxCell, TArray<FOSRMSAsteroidInfo>& Out)
{
	for (int32 Z = MinCell.Z; Z <= MaxCell.Z; ++Z)
	{
		for (int32 Y = MinCell.Y; Y <= MaxCell.Y; ++Y)
		{
			for (int32 X = MinCell.X; X <= MaxCell.X; ++X)
			{
				GenerateCell(S, FIntVector(X, Y, Z), Out);
			}
		}
	}
}

void FOSRMSAsteroidGenerator::GenerateInRange(const UOSRMSAsteroidFieldSettings& S, const FVector& C, double Range, TArray<FOSRMSAsteroidInfo>& Out)
{
	const double CellSize = EffectiveCellSize(S);
	const FIntVector MinCell(FMath::FloorToInt((C.X - Range) / CellSize), FMath::FloorToInt((C.Y - Range) / CellSize), FMath::FloorToInt((C.Z - Range) / CellSize));
	const FIntVector MaxCell(FMath::FloorToInt((C.X + Range) / CellSize), FMath::FloorToInt((C.Y + Range) / CellSize), FMath::FloorToInt((C.Z + Range) / CellSize));

	const int64 NumCells = int64(MaxCell.X - MinCell.X + 1) * int64(MaxCell.Y - MinCell.Y + 1) * int64(MaxCell.Z - MinCell.Z + 1);
	if (NumCells > 200000)
	{
		UE_LOG(LogOSRMSAsteroidGen, Warning, TEXT("Range too large: %lld cells. Nothing generated."), NumCells);
		return;
	}

	TArray<FOSRMSAsteroidInfo> All;
	GenerateBlock(S, MinCell, MaxCell, All);
	for (const FOSRMSAsteroidInfo& A : All)
	{
		if (FVector::Dist(A.PositionMeters, C) - A.RadiusMeters() <= Range) { Out.Add(A); }
	}
}