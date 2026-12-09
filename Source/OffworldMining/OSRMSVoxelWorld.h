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

// De asteroïde ligt zo in de wereld dat de bovenste punt (blok Z = 5000) op wereldhoogte 0 ligt.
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

struct FOSRMSBlockComposition
{
	uint8 Rock = 90;
	uint8 IronOre = 5;
	uint8 Carbon = 3;
	uint8 CopperOre = 2;
	uint8 Uranium = 0;

	int32 Sum() const
	{
		return int32(Rock) + IronOre + Carbon + CopperOre + Uranium;
	}
};

struct FOSRMSChunkEdits
{
	TArray<uint32> Bits;
	int32 RemovedCount = 0;
	bool bAllRemoved = false;
};

class FOSRMSVoxelWorld
{
public:
	// InShapeAmplitude 0 geeft een perfecte bol. Hoger geeft een onregelmatige vorm (maximaal 0,4).
	explicit FOSRMSVoxelWorld(double InRadiusMeters = 5000.0, int32 InSeed = 1, double InShapeAmplitude = 0.0);

	static FOSRMSBlockCoord WorldMetersToBlock(const FVector& Meters);

	bool IsInsideAsteroid(const FOSRMSBlockCoord& Coord) const;
	EOSRMSBlockState GetBlockState(const FOSRMSBlockCoord& Coord) const;
	FOSRMSBlockComposition GetComposition(const FOSRMSBlockCoord& Coord) const;
	bool RemoveBlock(const FOSRMSBlockCoord& Coord);

	EOSRMSChunkClass ClassifyChunk(const FOSRMSChunkCoord& Chunk) const;

	// Straal van het oppervlak in meters in de richting van Direction (hoeft niet genormaliseerd te zijn).
	double GetSurfaceRadius(const FVector& Direction) const;
	double GetMinSurfaceRadius() const { return RadiusMin; }
	double GetMaxSurfaceRadius() const { return RadiusMax; }
	// Veldwaarde voor het gladde oppervlak: 0,5 ligt op het oppervlak, hoger is rots, lager is lucht.
	double GetSurfaceField(const FOSRMSBlockCoord& Coord) const;
	double GetBaseRadius() const { return RadiusMeters; }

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

	double RadiusMeters;
	int32 Seed;
	double ShapeAmplitude;
	double RadiusMin;
	double RadiusMax;
	double SlopeBound = 0.0;
	int32 TotalRemoved = 0;
	int32 EditVersion = 0;
	TArray<float> ShapeTable;
	TMap<FOSRMSChunkCoord, FOSRMSChunkEdits> EditChunks;
};

FOSRMSVoxelWorld& OSRMSGetDebugVoxelWorld();