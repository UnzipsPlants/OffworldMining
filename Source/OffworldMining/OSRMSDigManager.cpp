#include "OSRMSDigManager.h"
#include "OSRMSDigger.h"
#include "OSRMSVoxelDebugChunk.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"

namespace
{
	const FIntVector GDirections[6] =
	{
		FIntVector(1, 0, 0), FIntVector(-1, 0, 0),
		FIntVector(0, 1, 0), FIntVector(0, -1, 0),
		FIntVector(0, 0, 1), FIntVector(0, 0, -1)
	};
}

AOSRMSDigManager::AOSRMSDigManager()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.1f;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

int32 AOSRMSDigManager::AddVolume(const FOSRMSBlockCoord& Min, const FIntVector& Size)
{
	const FOSRMSVoxelWorld& World = OSRMSGetDebugVoxelWorld();
	int32 Added = 0;
	for (int32 X = Min.X; X < Min.X + Size.X; ++X)
	{
		for (int32 Y = Min.Y; Y < Min.Y + Size.Y; ++Y)
		{
			for (int32 Z = Min.Z; Z < Min.Z + Size.Z; ++Z)
			{
				const FOSRMSBlockCoord Coord(X, Y, Z);
				if (World.GetBlockState(Coord) == EOSRMSBlockState::Solid && !Pending.Contains(Coord))
				{
					Pending.Add(Coord);
					++Added;
				}
			}
		}
	}
	return Added;
}

bool AOSRMSDigManager::RequestTarget(const FVector& FromMeters, FOSRMSBlockCoord& OutBlock, FVector& OutStandMeters)
{
	const FOSRMSVoxelWorld& World = OSRMSGetDebugVoxelWorld();
	double BestDistance = 1.0e30;
	bool bFound = false;
	FOSRMSBlockCoord BestBlock;
	FVector BestStand = FVector::ZeroVector;

	for (const FOSRMSBlockCoord& Block : Pending)
	{
		if (Claimed.Contains(Block))
		{
			continue;
		}
		for (const FIntVector& Dir : GDirections)
		{
			const FOSRMSBlockCoord Neighbour(Block.X + Dir.X, Block.Y + Dir.Y, Block.Z + Dir.Z);
			if (World.GetBlockState(Neighbour) == EOSRMSBlockState::Solid)
			{
				continue;
			}
			const FVector Stand(double(Neighbour.X) + 0.5, double(Neighbour.Y) + 0.5, double(Neighbour.Z) + 0.5);
			const double Distance = FVector::Dist(Stand, FromMeters);
			if (Distance < BestDistance)
			{
				BestDistance = Distance;
				BestBlock = Block;
				BestStand = Stand;
				bFound = true;
			}
		}
	}

	if (!bFound)
	{
		return false;
	}
	Claimed.Add(BestBlock);
	OutBlock = BestBlock;
	OutStandMeters = BestStand;
	return true;
}

void AOSRMSDigManager::ReleaseTarget(const FOSRMSBlockCoord& Block)
{
	Claimed.Remove(Block);
	Pending.Remove(Block);
}

void AOSRMSDigManager::OnBlockDug(const FOSRMSBlockCoord& Block)
{
	Claimed.Remove(Block);
	Pending.Remove(Block);
	++TotalDug;
	DirtyBlocks.Add(Block);
}

void AOSRMSDigManager::Deliver(const int32* Amounts)
{
	int64 Sum = 0;
	for (int32 i = 0; i < 5; ++i)
	{
		StockE[i] += Amounts[i];
		Sum += Amounts[i];
	}
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Aflevering: %lld E"), Sum);
}

void AOSRMSDigManager::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	UWorld* World = GetWorld();
	if (!World || DirtyBlocks.Num() == 0)
	{
		return;
	}

	TArray<FOSRMSBlockCoord> Dirty = MoveTemp(DirtyBlocks);
	DirtyBlocks.Reset();

	for (TActorIterator<AOSRMSVoxelDebugChunk> It(World); It; ++It)
	{
		for (const FOSRMSBlockCoord& B : Dirty)
		{
			if (It->OverlapsBlocks(FOSRMSBlockCoord(B.X - 3, B.Y - 3, B.Z - 3), FOSRMSBlockCoord(B.X + 3, B.Y + 3, B.Z + 3)))
			{
				It->Rebuild();
				break;
			}
		}
	}
}

void AOSRMSDigManager::LogStatus() const
{
	int32 DiggerCount = 0;
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<AOSRMSDigger> It(World); It; ++It)
		{
			++DiggerCount;
			const FVector P = It->GetPositionMeters();
			UE_LOG(LogOSRMSVoxel, Log, TEXT("  Digger %d: %s, lading %d E, positie (%.1f, %.1f, %.1f)"),
				DiggerCount, It->GetStateText(), It->GetLoadTotal(), P.X, P.Y, P.Z);
		}
	}

	int64 Total = 0;
	for (int32 i = 0; i < 5; ++i)
	{
		Total += StockE[i];
	}
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Diggers: %d | wachtende blokken: %d (geclaimd %d) | gegraven: %d | tijdschaal %.0fx"),
		DiggerCount, Pending.Num(), Claimed.Num(), TotalDug, TimeScale);
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Voorraad: Rock %lld E, IronOre %lld E, Carbon %lld E, CopperOre %lld E, Uranium %lld E | totaal %lld E"),
		StockE[0], StockE[1], StockE[2], StockE[3], StockE[4], Total);
}