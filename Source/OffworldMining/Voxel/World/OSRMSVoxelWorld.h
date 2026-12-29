#pragma once

#include "CoreMinimal.h"

DECLARE_LOG_CATEGORY_EXTERN(LogOSRMSVoxel, Log, All);

namespace OSRMSVoxelConstants
{
	constexpr int32 ChunkShift = 5;
	constexpr int32 ChunkSize = 1 << ChunkShift;
	constexpr int32 ChunkMask = ChunkSize - 1;
	constexpr int32 BlocksPerChunk = ChunkSize * ChunkSize * ChunkSize;
	constexpr int32 WordsPerChunk = BlocksPerChunk / 32;
	constexpr int32 ShapeTableSize = 129;
	// Number of resource categories in a block composition (see EOSRMSResource).
	constexpr int32 ResourceCount = 9;
}

struct FOSRMSBlockCoord
{
	int32 X = 0;
	int32 Y = 0;
	int32 Z = 0;

	FOSRMSBlockCoord() = default;
	FOSRMSBlockCoord(int32 InX, int32 InY, int32 InZ) : X(InX), Y(InY), Z(InZ) {}

	bool operator==(const FOSRMSBlockCoord& Other) const
	{
		return X == Other.X && Y == Other.Y && Z == Other.Z;
	}
};

FORCEINLINE uint32 GetTypeHash(const FOSRMSBlockCoord& C)
{
	return HashCombine(HashCombine(::GetTypeHash(C.X), ::GetTypeHash(C.Y)), ::GetTypeHash(C.Z));
}

struct FOSRMSChunkCoord
{
	int32 X = 0;
	int32 Y = 0;
	int32 Z = 0;

	FOSRMSChunkCoord() = default;
	FOSRMSChunkCoord(int32 InX, int32 InY, int32 InZ) : X(InX), Y(InY), Z(InZ) {}

	bool operator==(const FOSRMSChunkCoord& Other) const
	{
		return X == Other.X && Y == Other.Y && Z == Other.Z;
	}

	static FOSRMSChunkCoord FromBlock(const FOSRMSBlockCoord& B)
	{
		return FOSRMSChunkCoord(
			B.X >> OSRMSVoxelConstants::ChunkShift,
			B.Y >> OSRMSVoxelConstants::ChunkShift,
			B.Z >> OSRMSVoxelConstants::ChunkShift);
	}

	FOSRMSBlockCoord MinBlock() const
	{
		return FOSRMSBlockCoord(
			X * OSRMSVoxelConstants::ChunkSize,
			Y * OSRMSVoxelConstants::ChunkSize,
			Z * OSRMSVoxelConstants::ChunkSize);
	}
};

FORCEINLINE uint32 GetTypeHash(const FOSRMSChunkCoord& C)
{
	return HashCombine(HashCombine(::GetTypeHash(C.X), ::GetTypeHash(C.Y)), ::GetTypeHash(C.Z));
}

// The asteroid is placed in the world so that its top point (block Z = 5000) lies at world height 0.
FORCEINLINE FVector OSRMSAsteroidCentreWorldCm()
{
	return FVector(0.0, 0.0, -500000.0);
}

FORCEINLINE FVector OSRMSBlockToWorldCm(const FOSRMSBlockCoord& B)
{
	return FVector(double(B.X), double(B.Y), double(B.Z)) * 100.0 + OSRMSAsteroidCentreWorldCm();
}

enum class EOSRMSBlockState : uint8
{
	Outside,
	Solid,
	Removed
};

enum class EOSRMSChunkClass : uint8
{
	Empty,
	Solid,
	Mixed
};

// Order of the resources in loads and stock arrays. The first five keep their original positions.
enum class EOSRMSResource : uint8
{
	Rock = 0,
	IronOre = 1,
	Carbon = 2,
	CopperOre = 3,
	Uranium = 4,
	SilicateRock = 5,
	NickelMaterial = 6,
	TitaniumMinerals = 7,
	HydratedMinerals = 8
};

FORCEINLINE const TCHAR* OSRMSGetResourceName(int32 Index)
{
	static const TCHAR* const Names[OSRMSVoxelConstants::ResourceCount] =
	{
		TEXT("Rock"), TEXT("IronOre"), TEXT("Carbon"), TEXT("CopperOre"), TEXT("Uranium"),
		TEXT("SilicateRock"), TEXT("NickelMaterial"), TEXT("TitaniumMinerals"), TEXT("HydratedMinerals")
	};
	return (Index >= 0 && Index < OSRMSVoxelConstants::ResourceCount) ? Names[Index] : TEXT("?");
}

// Composition of one block in percentages (1% = 1 E). The values always add up to 100.
// Rock and SilicateRock are both gesteente: SilicateRock is a part of the rock, never counted twice.
// The default values are the composition outside veins.
struct FOSRMSBlockComposition
{
	uint8 Rock = 50;
	uint8 SilicateRock = 35;
	uint8 IronOre = 5;
	uint8 Carbon = 3;
	uint8 CopperOre = 2;
	uint8 NickelMaterial = 2;
	uint8 TitaniumMinerals = 1;
	uint8 HydratedMinerals = 2;
	uint8 Uranium = 0;

	int32 Sum() const
	{
		return int32(Rock) + SilicateRock + IronOre + Carbon + CopperOre + NickelMaterial + TitaniumMinerals + HydratedMinerals + Uranium;
	}

	// Writes the amounts in EOSRMSResource order.
	void GetAmounts(int32(&Out)[OSRMSVoxelConstants::ResourceCount]) const
	{
		Out[int32(EOSRMSResource::Rock)] = Rock;
		Out[int32(EOSRMSResource::IronOre)] = IronOre;
		Out[int32(EOSRMSResource::Carbon)] = Carbon;
		Out[int32(EOSRMSResource::CopperOre)] = CopperOre;
		Out[int32(EOSRMSResource::Uranium)] = Uranium;
		Out[int32(EOSRMSResource::SilicateRock)] = SilicateRock;
		Out[int32(EOSRMSResource::NickelMaterial)] = NickelMaterial;
		Out[int32(EOSRMSResource::TitaniumMinerals)] = TitaniumMinerals;
		Out[int32(EOSRMSResource::HydratedMinerals)] = HydratedMinerals;
	}
};

struct FOSRMSChunkEdits
{
	TArray<uint32> Bits;
	int32 RemovedCount = 0;
	bool bAllRemoved = false;
};

// An oriented box in which blocks may not be removed (for example under the HIVE).
// All values are in meters from the asteroid centre; the axes must be unit vectors.
struct FOSRMSProtectedBox
{
	FVector Centre = FVector::ZeroVector;
	FVector AxisX = FVector(1.0, 0.0, 0.0);
	FVector AxisY = FVector(0.0, 1.0, 0.0);
	FVector AxisZ = FVector(0.0, 0.0, 1.0);
	FVector HalfExtents = FVector::ZeroVector;
};

// Settings for broad, shallow craters. All lengths are in meters. Count 0 means no craters.
struct FOSRMSCraterSettings
{
	int32 Count = 0;
	double MinRadius = 100.0;
	double MaxRadius = 600.0;
	double MinDepth = 10.0;
	double MaxDepth = 80.0;
};

class FOSRMSVoxelWorld
{
public:
	// InShapeAmplitude 0 gives a perfect sphere. Higher gives an irregular shape (maximum 0.4).
	explicit FOSRMSVoxelWorld(double InRadiusMeters = 5000.0, int32 InSeed = 1, double InShapeAmplitude = 0.0, const FOSRMSCraterSettings& InCraters = FOSRMSCraterSettings());

	static FOSRMSBlockCoord WorldMetersToBlock(const FVector& Meters);

	bool IsInsideAsteroid(const FOSRMSBlockCoord& Coord) const;
	EOSRMSBlockState GetBlockState(const FOSRMSBlockCoord& Coord) const;
	FOSRMSBlockComposition GetComposition(const FOSRMSBlockCoord& Coord) const;
	bool RemoveBlock(const FOSRMSBlockCoord& Coord);

	// Protected boxes: blocks inside cannot be removed. Used for the area under and around the HIVE.
	void AddProtectedBox(const FOSRMSProtectedBox& Box);
	void ClearProtectedBoxes();
	bool IsProtected(const FOSRMSBlockCoord& Coord) const;
	int32 GetProtectedBoxCount() const { return ProtectedBoxes.Num(); }

	EOSRMSChunkClass ClassifyChunk(const FOSRMSChunkCoord& Chunk) const;

	// Radius of the surface in meters in the direction of Direction (does not need to be normalised).
	double GetSurfaceRadius(const FVector& Direction) const;
	// Brightness factor for the surface colour inside and around the craters near the start point.
	float GetCraterShade(const FVector& PositionMeters) const;
	double GetMinSurfaceRadius() const { return RadiusMin; }
	double GetMaxSurfaceRadius() const { return RadiusMax; }
	// Field value for the smooth surface: 0.5 lies on the surface, higher is rock, lower is air.
	double GetSurfaceField(const FOSRMSBlockCoord& Coord) const;
	double GetBaseRadius() const { return RadiusMeters; }
	// Rocks within RangeMeters of the start point (+Z). X, Y, Z = centre in meters, W = radius.
	void GetRocksNearTop(double RangeMeters, TArray<FVector4>& OutRocks) const;

	int32 GetRemovedCount() const { return TotalRemoved; }
	int32 GetEditVersion() const { return EditVersion; }
	int32 GetEditedChunkCount() const { return EditChunks.Num(); }
	SIZE_T GetEditMemoryBytes() const;
	bool SaveEdits(const FString& FilePath, FString& OutMessage) const;
	bool LoadEdits(const FString& FilePath, FString& OutMessage);
	void ClearEdits();
	int32 GetSeed() const { return Seed; }

private:
	bool IsRemoved(const FOSRMSBlockCoord& Coord) const;
	bool HasEditsNear(const FOSRMSChunkCoord& Chunk) const;
	void BuildShapeTable();
	double SurfaceRadiusAt(double X, double Y, double Z) const;
	// Rock in one cell of the rock grid (centre and radius), created on first use.
	FVector4 GetRockCell(const FIntVector& Cell) const;
	// How deep a position lies inside a rock in meters, negative outside.
	double RockDepth(const FVector& Position) const;

	double RadiusMeters;
	int32 Seed;
	double ShapeAmplitude;
	double RadiusMin;
	double RadiusMax;
	FOSRMSCraterSettings Craters;
	double SlopeBound = 0.0;
	int32 TotalRemoved = 0;
	int32 EditVersion = 0;
	TArray<float> ShapeTable;
	mutable TMap<FIntVector, FVector4> RockCells;
	TMap<FOSRMSChunkCoord, FOSRMSChunkEdits> EditChunks;
	TArray<FOSRMSProtectedBox> ProtectedBoxes;
};

FOSRMSVoxelWorld& OSRMSGetDebugVoxelWorld();