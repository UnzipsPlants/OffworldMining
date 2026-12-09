#include "OSRMSVoxelWorld.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/ArrayWriter.h"
#include "Serialization/MemoryReader.h"

DEFINE_LOG_CATEGORY(LogOSRMSVoxel);

namespace
{
	FORCEINLINE uint32 LocalIndex(const FOSRMSBlockCoord& C)
	{
		using namespace OSRMSVoxelConstants;
		return uint32(C.X & ChunkMask)
			| (uint32(C.Y & ChunkMask) << ChunkShift)
			| (uint32(C.Z & ChunkMask) << (2 * ChunkShift));
	}

	// Tijdelijke aderwaarden (rekenscenario §4.2, geen besluit over wereldgeneratie).
	constexpr int32 CellShift = 6;
	constexpr double CellSizeMeters = 64.0;
	constexpr double ChanceNoVein = 0.40;
	constexpr double ChanceIronEnd = 0.62;
	constexpr double ChanceCarbonEnd = 0.80;
	constexpr double ChanceCopperEnd = 0.98;

	enum class EVeinType : uint8 { None, Iron, Carbon, Copper, Uranium };

	struct FVein
	{
		EVeinType Type = EVeinType::None;
		FVector Centre = FVector::ZeroVector;
		double Radius = 0.0;
	};

	FORCEINLINE uint32 HashU32(uint32 H)
	{
		H ^= H >> 16;
		H *= 0x7feb352dU;
		H ^= H >> 15;
		H *= 0x846ca68bU;
		H ^= H >> 16;
		return H;
	}

	uint32 HashCell(int32 Cx, int32 Cy, int32 Cz, int32 Seed, uint32 Salt)
	{
		uint32 H = uint32(Seed) * 0x9E3779B1U + Salt * 0x85EBCA6BU;
		H = HashU32(H ^ (uint32(Cx) * 0x27D4EB2FU));
		H = HashU32(H ^ (uint32(Cy) * 0x165667B1U));
		H = HashU32(H ^ (uint32(Cz) * 0xC2B2AE35U));
		return H;
	}

	FORCEINLINE double Unit(uint32 H)
	{
		return double(H) / 4294967296.0;
	}

	bool GetVein(int32 Seed, int32 Cx, int32 Cy, int32 Cz, FVein& Out)
	{
		const double Roll = Unit(HashCell(Cx, Cy, Cz, Seed, 1));
		if (Roll < ChanceNoVein)
		{
			return false;
		}

		if (Roll < ChanceIronEnd) { Out.Type = EVeinType::Iron; }
		else if (Roll < ChanceCarbonEnd) { Out.Type = EVeinType::Carbon; }
		else if (Roll < ChanceCopperEnd) { Out.Type = EVeinType::Copper; }
		else { Out.Type = EVeinType::Uranium; }

		Out.Centre = FVector(
			(double(Cx) + Unit(HashCell(Cx, Cy, Cz, Seed, 2))) * CellSizeMeters,
			(double(Cy) + Unit(HashCell(Cx, Cy, Cz, Seed, 3))) * CellSizeMeters,
			(double(Cz) + Unit(HashCell(Cx, Cy, Cz, Seed, 4))) * CellSizeMeters);

		const double RadiusRoll = Unit(HashCell(Cx, Cy, Cz, Seed, 5));
		Out.Radius = (Out.Type == EVeinType::Uranium) ? (2.0 + 1.0 * RadiusRoll) : (6.0 + 8.0 * RadiusRoll);
		return true;
	}

	// Gladde 3D-ruis met waarden tussen -1 en 1.
	double ValueNoise3(double X, double Y, double Z, int32 Seed)
	{
		const int32 Ix = FMath::FloorToInt32(X);
		const int32 Iy = FMath::FloorToInt32(Y);
		const int32 Iz = FMath::FloorToInt32(Z);
		const double Fx = X - double(Ix);
		const double Fy = Y - double(Iy);
		const double Fz = Z - double(Iz);

		auto Smooth = [](double T) { return T * T * (3.0 - 2.0 * T); };
		const double Sx = Smooth(Fx);
		const double Sy = Smooth(Fy);
		const double Sz = Smooth(Fz);

		auto Corner = [&](int32 Dx, int32 Dy, int32 Dz)
			{
				return Unit(HashCell(Ix + Dx, Iy + Dy, Iz + Dz, Seed, 11)) * 2.0 - 1.0;
			};

		const double X00 = FMath::Lerp(Corner(0, 0, 0), Corner(1, 0, 0), Sx);
		const double X10 = FMath::Lerp(Corner(0, 1, 0), Corner(1, 1, 0), Sx);
		const double X01 = FMath::Lerp(Corner(0, 0, 1), Corner(1, 0, 1), Sx);
		const double X11 = FMath::Lerp(Corner(0, 1, 1), Corner(1, 1, 1), Sx);
		const double Y0 = FMath::Lerp(X00, X10, Sy);
		const double Y1 = FMath::Lerp(X01, X11, Sy);
		return FMath::Lerp(Y0, Y1, Sz);
	}

	// Drie lagen ruis op een eenheidsrichting: grote vorm, middelgrote bulten, kleinere bulten.
	double Fbm(const FVector& D, int32 Seed)
	{
		const double Freqs[3] = { 1.3, 2.6, 5.2 };
		const double Weights[3] = { 1.0, 0.5, 0.25 };
		double Sum = 0.0;
		for (int32 i = 0; i < 3; ++i)
		{
			const double F = Freqs[i];
			Sum += Weights[i] * ValueNoise3(D.X * F + 7.3 * i, D.Y * F + 3.1 * i, D.Z * F + 5.7 * i, Seed);
		}
		return Sum / 1.75;
	}
}

FOSRMSVoxelWorld::FOSRMSVoxelWorld(double InRadiusMeters, int32 InSeed, double InShapeAmplitude)
	: RadiusMeters(InRadiusMeters)
	, Seed(InSeed)
	, ShapeAmplitude(FMath::Clamp(InShapeAmplitude, 0.0, 0.4))
	, RadiusMin(InRadiusMeters)
	, RadiusMax(InRadiusMeters)
{
	if (ShapeAmplitude > 0.0)
	{
		BuildShapeTable();
	}
}

void FOSRMSVoxelWorld::BuildShapeTable()
{
	const int32 N = OSRMSVoxelConstants::ShapeTableSize;
	const int32 Total = 6 * N * N;
	ShapeTable.SetNumUninitialized(Total);

	TArray<FVector> Dirs;
	TArray<double> Radii;
	Dirs.SetNumUninitialized(Total);
	Radii.SetNumUninitialized(Total);

	// De bovenkant (+Z) blijft op de basisstraal.
	const double Reference = Fbm(FVector(0.0, 0.0, 1.0), Seed);
	double Lowest = 1.0e30;
	double Highest = 0.0;

	for (int32 Face = 0; Face < 6; ++Face)
	{
		for (int32 J = 0; J < N; ++J)
		{
			for (int32 I = 0; I < N; ++I)
			{
				const double U = double(I) / double(N - 1) * 2.0 - 1.0;
				const double V = double(J) / double(N - 1) * 2.0 - 1.0;
				FVector D;
				switch (Face)
				{
				case 0:  D = FVector(1.0, U, V); break;
				case 1:  D = FVector(-1.0, U, V); break;
				case 2:  D = FVector(U, 1.0, V); break;
				case 3:  D = FVector(U, -1.0, V); break;
				case 4:  D = FVector(U, V, 1.0); break;
				default: D = FVector(U, V, -1.0); break;
				}
				D = D.GetSafeNormal();

				const double R = RadiusMeters * (1.0 + ShapeAmplitude * (Fbm(D, Seed) - Reference));
				const int32 Index = Face * N * N + J * N + I;
				Dirs[Index] = D;
				Radii[Index] = R;
				ShapeTable[Index] = float(R);
				Lowest = FMath::Min(Lowest, R);
				Highest = FMath::Max(Highest, R);
			}
		}
	}

	double MaxSlope = 0.0;
	for (int32 Face = 0; Face < 6; ++Face)
	{
		for (int32 J = 0; J < N; ++J)
		{
			for (int32 I = 0; I < N; ++I)
			{
				const int32 Index = Face * N * N + J * N + I;
				if (I + 1 < N)
				{
					const int32 Next = Index + 1;
					const double Chord = (Dirs[Index] - Dirs[Next]).Size() * RadiusMeters;
					if (Chord > KINDA_SMALL_NUMBER)
					{
						MaxSlope = FMath::Max(MaxSlope, FMath::Abs(Radii[Index] - Radii[Next]) / Chord);
					}
				}
				if (J + 1 < N)
				{
					const int32 Next = Index + N;
					const double Chord = (Dirs[Index] - Dirs[Next]).Size() * RadiusMeters;
					if (Chord > KINDA_SMALL_NUMBER)
					{
						MaxSlope = FMath::Max(MaxSlope, FMath::Abs(Radii[Index] - Radii[Next]) / Chord);
					}
				}
			}
		}
	}

	RadiusMin = Lowest - 1.0;
	RadiusMax = Highest + 1.0;
	SlopeBound = MaxSlope * 1.5;
}

double FOSRMSVoxelWorld::SurfaceRadiusAt(double X, double Y, double Z) const
{
	const double Ax = FMath::Abs(X);
	const double Ay = FMath::Abs(Y);
	const double Az = FMath::Abs(Z);

	int32 Face;
	double Major;
	double U;
	double V;
	if (Ax >= Ay && Ax >= Az)
	{
		Major = Ax; Face = (X > 0.0) ? 0 : 1; U = Y; V = Z;
	}
	else if (Ay >= Az)
	{
		Major = Ay; Face = (Y > 0.0) ? 2 : 3; U = X; V = Z;
	}
	else
	{
		Major = Az; Face = (Z > 0.0) ? 4 : 5; U = X; V = Y;
	}
	if (Major <= 0.0)
	{
		return RadiusMeters;
	}
	U /= Major;
	V /= Major;

	const int32 N = OSRMSVoxelConstants::ShapeTableSize;
	const double Fu = (U * 0.5 + 0.5) * double(N - 1);
	const double Fv = (V * 0.5 + 0.5) * double(N - 1);
	const int32 I0 = FMath::Clamp(FMath::FloorToInt32(Fu), 0, N - 2);
	const int32 J0 = FMath::Clamp(FMath::FloorToInt32(Fv), 0, N - 2);
	const double Tu = Fu - double(I0);
	const double Tv = Fv - double(J0);

	const float* Base = ShapeTable.GetData() + Face * N * N;
	const double R00 = Base[J0 * N + I0];
	const double R10 = Base[J0 * N + I0 + 1];
	const double R01 = Base[(J0 + 1) * N + I0];
	const double R11 = Base[(J0 + 1) * N + I0 + 1];
	return FMath::Lerp(FMath::Lerp(R00, R10, Tu), FMath::Lerp(R01, R11, Tu), Tv);
}

double FOSRMSVoxelWorld::GetSurfaceRadius(const FVector& Direction) const
{
	if (ShapeAmplitude <= 0.0)
	{
		return RadiusMeters;
	}
	return SurfaceRadiusAt(Direction.X, Direction.Y, Direction.Z);
}

FOSRMSBlockCoord FOSRMSVoxelWorld::WorldMetersToBlock(const FVector& Meters)
{
	return FOSRMSBlockCoord(
		FMath::FloorToInt32(Meters.X),
		FMath::FloorToInt32(Meters.Y),
		FMath::FloorToInt32(Meters.Z));
}

bool FOSRMSVoxelWorld::IsInsideAsteroid(const FOSRMSBlockCoord& Coord) const
{
	const double Cx = double(Coord.X) + 0.5;
	const double Cy = double(Coord.Y) + 0.5;
	const double Cz = double(Coord.Z) + 0.5;
	const double DistSq = Cx * Cx + Cy * Cy + Cz * Cz;
	if (ShapeAmplitude <= 0.0)
	{
		return DistSq <= RadiusMeters * RadiusMeters;
	}
	const double R = SurfaceRadiusAt(Cx, Cy, Cz);
	return DistSq <= R * R;
}

bool FOSRMSVoxelWorld::IsRemoved(const FOSRMSBlockCoord& Coord) const
{
	const FOSRMSChunkEdits* Edits = EditChunks.Find(FOSRMSChunkCoord::FromBlock(Coord));
	if (!Edits)
	{
		return false;
	}
	if (Edits->bAllRemoved)
	{
		return true;
	}
	const uint32 Index = LocalIndex(Coord);
	return (Edits->Bits[Index >> 5] & (1u << (Index & 31))) != 0;
}

EOSRMSBlockState FOSRMSVoxelWorld::GetBlockState(const FOSRMSBlockCoord& Coord) const
{
	if (!IsInsideAsteroid(Coord))
	{
		return EOSRMSBlockState::Outside;
	}
	return IsRemoved(Coord) ? EOSRMSBlockState::Removed : EOSRMSBlockState::Solid;
}

FOSRMSBlockComposition FOSRMSVoxelWorld::GetComposition(const FOSRMSBlockCoord& Coord) const
{
	const FVector P(double(Coord.X) + 0.5, double(Coord.Y) + 0.5, double(Coord.Z) + 0.5);
	const int32 Cx = Coord.X >> CellShift;
	const int32 Cy = Coord.Y >> CellShift;
	const int32 Cz = Coord.Z >> CellShift;

	double BestT = 2.0;
	EVeinType BestType = EVeinType::None;
	for (int32 Dx = -1; Dx <= 1; ++Dx)
	{
		for (int32 Dy = -1; Dy <= 1; ++Dy)
		{
			for (int32 Dz = -1; Dz <= 1; ++Dz)
			{
				FVein Vein;
				if (!GetVein(Seed, Cx + Dx, Cy + Dy, Cz + Dz, Vein))
				{
					continue;
				}
				const double T = FVector::Dist(P, Vein.Centre) / Vein.Radius;
				if (T < BestT)
				{
					BestT = T;
					BestType = Vein.Type;
				}
			}
		}
	}

	FOSRMSBlockComposition C;
	if (BestT > 1.0)
	{
		return C;
	}

	const bool bCore = BestT <= 0.5;
	switch (BestType)
	{
	case EVeinType::Iron:
		C.Rock = bCore ? 40 : 60; C.IronOre = bCore ? 60 : 35; C.Carbon = bCore ? 0 : 5; C.CopperOre = 0; C.Uranium = 0;
		break;
	case EVeinType::Carbon:
		C.Rock = bCore ? 40 : 60; C.IronOre = 0; C.Carbon = bCore ? 60 : 40; C.CopperOre = 0; C.Uranium = 0;
		break;
	case EVeinType::Copper:
		C.Rock = bCore ? 40 : 65; C.IronOre = 0; C.Carbon = 0; C.CopperOre = bCore ? 60 : 35; C.Uranium = 0;
		break;
	case EVeinType::Uranium:
		C.Rock = 95; C.IronOre = 0; C.Carbon = 0; C.CopperOre = 0; C.Uranium = 5;
		break;
	default:
		break;
	}
	return C;
}

bool FOSRMSVoxelWorld::RemoveBlock(const FOSRMSBlockCoord& Coord)
{
	if (GetBlockState(Coord) != EOSRMSBlockState::Solid)
	{
		return false;
	}

	using namespace OSRMSVoxelConstants;
	FOSRMSChunkEdits& Edits = EditChunks.FindOrAdd(FOSRMSChunkCoord::FromBlock(Coord));
	if (Edits.Bits.Num() == 0)
	{
		Edits.Bits.Reserve(WordsPerChunk);
		Edits.Bits.SetNumZeroed(WordsPerChunk);
	}

	const uint32 Index = LocalIndex(Coord);
	Edits.Bits[Index >> 5] |= (1u << (Index & 31));
	++Edits.RemovedCount;
	++TotalRemoved;
	++EditVersion;

	if (Edits.RemovedCount >= BlocksPerChunk)
	{
		Edits.bAllRemoved = true;
		Edits.Bits.Empty();
	}
	return true;
}

bool FOSRMSVoxelWorld::HasEditsNear(const FOSRMSChunkCoord& Chunk) const
{
	for (int32 Dx = -1; Dx <= 1; ++Dx)
	{
		for (int32 Dy = -1; Dy <= 1; ++Dy)
		{
			for (int32 Dz = -1; Dz <= 1; ++Dz)
			{
				if (EditChunks.Contains(FOSRMSChunkCoord(Chunk.X + Dx, Chunk.Y + Dy, Chunk.Z + Dz)))
				{
					return true;
				}
			}
		}
	}
	return false;
}

EOSRMSChunkClass FOSRMSVoxelWorld::ClassifyChunk(const FOSRMSChunkCoord& Chunk) const
{
	const FOSRMSBlockCoord Min = Chunk.MinBlock();
	const double Half = double(OSRMSVoxelConstants::ChunkSize) * 0.5;
	const FVector Centre(double(Min.X) + Half, double(Min.Y) + Half, double(Min.Z) + Half);
	const double Dc = Centre.Size();
	const double HalfDiag = Half * 1.7320508075688772;
	const double Margin = 4.0;

	double RLow = RadiusMeters;
	double RHigh = RadiusMeters;
	if (ShapeAmplitude > 0.0)
	{
		RLow = RadiusMin;
		RHigh = RadiusMax;
		if (Dc > 3.0 * HalfDiag)
		{
			const double Rc = SurfaceRadiusAt(Centre.X, Centre.Y, Centre.Z);
			const double Arc = HalfDiag / (Dc - HalfDiag);
			const double M = SlopeBound * RadiusMeters * Arc + 1.0;
			RLow = Rc - M;
			RHigh = Rc + M;
		}
	}

	if (Dc - HalfDiag > RHigh + Margin)
	{
		return EOSRMSChunkClass::Empty;
	}
	if (Dc + HalfDiag < RLow - Margin && !HasEditsNear(Chunk))
	{
		return EOSRMSChunkClass::Solid;
	}
	return EOSRMSChunkClass::Mixed;
}

SIZE_T FOSRMSVoxelWorld::GetEditMemoryBytes() const
{
	SIZE_T Bytes = EditChunks.GetAllocatedSize();
	for (const TPair<FOSRMSChunkCoord, FOSRMSChunkEdits>& Pair : EditChunks)
	{
		Bytes += Pair.Value.Bits.GetAllocatedSize();
	}
	return Bytes;
}

namespace
{
	constexpr uint32 EditFileMagic = 0x4D53524F;
	constexpr int32 EditFileVersion = 1;
}

void FOSRMSVoxelWorld::ClearEdits()
{
	EditChunks.Empty();
	TotalRemoved = 0;
	++EditVersion;
}

bool FOSRMSVoxelWorld::SaveEdits(const FString& FilePath, FString& OutMessage) const
{
	FArrayWriter Writer;
	uint32 Magic = EditFileMagic;
	int32 Version = EditFileVersion;
	double Base = RadiusMeters;
	int32 SeedValue = Seed;
	double Amplitude = ShapeAmplitude;
	int32 ChunkCount = EditChunks.Num();
	Writer << Magic << Version << Base << SeedValue << Amplitude << ChunkCount;

	for (const TPair<FOSRMSChunkCoord, FOSRMSChunkEdits>& Pair : EditChunks)
	{
		int32 X = Pair.Key.X;
		int32 Y = Pair.Key.Y;
		int32 Z = Pair.Key.Z;
		uint8 bAll = Pair.Value.bAllRemoved ? 1 : 0;
		Writer << X << Y << Z << bAll;
		if (!bAll)
		{
			TArray<uint32> Bits = Pair.Value.Bits;
			Writer << Bits;
		}
	}

	IFileManager::Get().MakeDirectory(*FPaths::GetPath(FilePath), true);
	if (!FFileHelper::SaveArrayToFile(Writer, *FilePath))
	{
		OutMessage = TEXT("Het bestand kon niet worden geschreven.");
		return false;
	}
	OutMessage = FString::Printf(TEXT("%d chunks opgeslagen, %d blokken weggehaald, %lld bytes"),
		ChunkCount, TotalRemoved, int64(Writer.Num()));
	return true;
}

bool FOSRMSVoxelWorld::LoadEdits(const FString& FilePath, FString& OutMessage)
{
	TArray<uint8> Data;
	if (!FFileHelper::LoadFileToArray(Data, *FilePath))
	{
		OutMessage = TEXT("Bestand niet gevonden of niet leesbaar.");
		return false;
	}

	FMemoryReader Reader(Data);
	uint32 Magic = 0;
	int32 Version = 0;
	double Base = 0.0;
	int32 SeedValue = 0;
	double Amplitude = 0.0;
	int32 ChunkCount = 0;
	Reader << Magic << Version << Base << SeedValue << Amplitude << ChunkCount;

	if (Reader.IsError() || Magic != EditFileMagic)
	{
		OutMessage = TEXT("Dit is geen geldig bestand.");
		return false;
	}
	if (Version != EditFileVersion)
	{
		OutMessage = TEXT("Onbekende bestandsversie.");
		return false;
	}
	if (!FMath::IsNearlyEqual(Base, RadiusMeters, 1.0e-6) || SeedValue != Seed || !FMath::IsNearlyEqual(Amplitude, ShapeAmplitude, 1.0e-9))
	{
		OutMessage = TEXT("Het bestand hoort bij een andere wereld (straal, seed of vorm).");
		return false;
	}
	if (ChunkCount < 0 || ChunkCount > 50000000)
	{
		OutMessage = TEXT("Het bestand is beschadigd (aantal chunks).");
		return false;
	}

	using namespace OSRMSVoxelConstants;
	TMap<FOSRMSChunkCoord, FOSRMSChunkEdits> Loaded;
	int32 Total = 0;
	for (int32 i = 0; i < ChunkCount; ++i)
	{
		int32 X = 0;
		int32 Y = 0;
		int32 Z = 0;
		uint8 bAll = 0;
		Reader << X << Y << Z << bAll;
		if (Reader.IsError())
		{
			OutMessage = TEXT("Het bestand is afgekapt of beschadigd.");
			return false;
		}

		FOSRMSChunkEdits Edits;
		if (bAll)
		{
			Edits.bAllRemoved = true;
			Edits.RemovedCount = BlocksPerChunk;
		}
		else
		{
			Reader << Edits.Bits;
			if (Reader.IsError() || Edits.Bits.Num() != WordsPerChunk)
			{
				OutMessage = TEXT("Het bestand is afgekapt of beschadigd.");
				return false;
			}
			int32 Count = 0;
			for (uint32 Word : Edits.Bits)
			{
				Count += int32(FMath::CountBits(Word));
			}
			Edits.RemovedCount = Count;
		}
		Total += Edits.RemovedCount;
		Loaded.Add(FOSRMSChunkCoord(X, Y, Z), MoveTemp(Edits));
	}

	EditChunks = MoveTemp(Loaded);
	TotalRemoved = Total;
	++EditVersion;
	OutMessage = FString::Printf(TEXT("%d chunks geladen, %d blokken weggehaald"), ChunkCount, TotalRemoved);
	return true;
}

double FOSRMSVoxelWorld::GetSurfaceField(const FOSRMSBlockCoord& Coord) const
{
	if (IsRemoved(Coord))
	{
		return 0.0;
	}

	const double Cx = double(Coord.X) + 0.5;
	const double Cy = double(Coord.Y) + 0.5;
	const double Cz = double(Coord.Z) + 0.5;
	const double Dist = FMath::Sqrt(Cx * Cx + Cy * Cy + Cz * Cz);
	const double R = (ShapeAmplitude > 0.0) ? SurfaceRadiusAt(Cx, Cy, Cz) : RadiusMeters;
	const double Depth = R - Dist;
	return 0.5 + 0.5 * FMath::Clamp(Depth, -1.0, 1.0);
}