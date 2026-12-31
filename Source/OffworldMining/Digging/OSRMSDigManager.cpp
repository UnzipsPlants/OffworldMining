#include "OSRMSDigManager.h"
#include "OSRMSDigger.h"
#include "OSRMSVoxelDebugChunk.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "OSRMSDevStats.h"
#include "HAL/PlatformTime.h"

namespace
{
	const FIntVector GDirections[6] =
	{
		FIntVector(1, 0, 0), FIntVector(-1, 0, 0),
		FIntVector(0, 1, 0), FIntVector(0, -1, 0),
		FIntVector(0, 0, 1), FIntVector(0, 0, -1)
	};

	// "Up" is the axis that points most directly away from the centre of the asteroid, so a layer is one flat level of blocks.
	FIntVector UpAxisOf(const FOSRMSBlockCoord& Block)
	{
		const double X = double(Block.X) + 0.5;
		const double Y = double(Block.Y) + 0.5;
		const double Z = double(Block.Z) + 0.5;
		if (FMath::Abs(Z) >= FMath::Abs(X) && FMath::Abs(Z) >= FMath::Abs(Y))
		{
			return FIntVector(0, 0, Z >= 0.0 ? 1 : -1);
		}
		if (FMath::Abs(X) >= FMath::Abs(Y))
		{
			return FIntVector(X >= 0.0 ? 1 : -1, 0, 0);
		}
		return FIntVector(0, Y >= 0.0 ? 1 : -1, 0);
	}
}

static TAutoConsoleVariable<int32> CVarMaxDiggers(
	TEXT("OSRMS.Digger.MaxCount"), 8,
	TEXT("Maximum number of Diggers (1 to 100000). The default of 8 is a temporary test limit."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarLogDeliveries(
	TEXT("OSRMS.Digger.LogDeliveries"), 1,
	TEXT("1 = log every delivery of a Digger, 0 = silent."),
	ECVF_Default);

int32 AOSRMSDigManager::GetMaxDiggers()
{
	return FMath::Clamp(CVarMaxDiggers.GetValueOnGameThread(), 1, 100000);
}

AOSRMSDigManager::AOSRMSDigManager()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.1f;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

int32 AOSRMSDigManager::AddVolume(const FOSRMSBlockCoord& Min, const FIntVector& Size, int32* OutProtectedSkipped, const FIntVector& Inward)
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
				if (World.GetBlockState(Coord) != EOSRMSBlockState::Solid || Pending.Contains(Coord))
				{
					continue;
				}
				if (World.IsProtected(Coord))
				{
					if (OutProtectedSkipped)
					{
						++(*OutProtectedSkipped);
					}
					continue;
				}
				Pending.Add(Coord);
				if (Inward != FIntVector(0, 0, 0))
				{
					const FIntVector Local(X - Min.X, Y - Min.Y, Z - Min.Z);
					int32 Slice = 0;
					for (int32 Axis = 0; Axis < 3; ++Axis)
					{
						if (Inward[Axis] > 0)
						{
							Slice += Local[Axis];
						}
						else if (Inward[Axis] < 0)
						{
							Slice += Size[Axis] - 1 - Local[Axis];
						}
					}
					Slices.Add(Coord, Slice);
				}
				if (IsExposed(Coord))
				{
					Available.Add(Coord);
				}
				++Added;
			}
		}
	}
	return Added;
}

bool AOSRMSDigManager::RequestTarget(const FVector& FromMeters, FOSRMSBlockCoord& OutBlock, FVector& OutStandMeters)
{
	FOSRMSDevCounters& DevCounters = OSRMSGetDevCounters();
	FOSRMSDevTimer DevTimer(DevCounters.RequestTargetSeconds);
	++DevCounters.RequestTargetCalls;

	FOSRMSBlockCoord BestBlock;
	FVector BestStand = FVector::ZeroVector;
	double BestDistance = 0.0;
	bool bFound = false;

	if (OSRMSDevUseOldTargetSearch())
	{
		bFound = FindBestTarget(Pending, FromMeters, BestBlock, BestStand, BestDistance, nullptr);
	}
	else
	{
		MaybeRebuildAvailable();
		TArray<FOSRMSBlockCoord> Stale;
		bFound = FindBestTarget(Available, FromMeters, BestBlock, BestStand, BestDistance, &Stale);
		for (const FOSRMSBlockCoord& Old : Stale)
		{
			Available.Remove(Old);
		}

		if (OSRMSDevVerifyTargetSearch())
		{
			FOSRMSBlockCoord CheckBlock;
			FVector CheckStand = FVector::ZeroVector;
			double CheckDistance = 0.0;
			const bool bCheckFound = FindBestTarget(Pending, FromMeters, CheckBlock, CheckStand, CheckDistance, nullptr);
			const bool bSame = (bCheckFound == bFound) && (!bFound || FMath::IsNearlyEqual(CheckDistance, BestDistance, 1.0e-6));
			if (!bSame && TargetSearchMismatches < 20)
			{
				++TargetSearchMismatches;
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Target search mismatch: fast method %s (distance %.3f), full scan %s (distance %.3f)."),
					bFound ? TEXT("found") : TEXT("nothing"), BestDistance,
					bCheckFound ? TEXT("found") : TEXT("nothing"), CheckDistance);
			}
		}
	}

	if (!bFound)
	{
		++DevCounters.RequestTargetFailed;
		return false;
	}
	Claimed.Add(BestBlock);
	Available.Remove(BestBlock);
	OutBlock = BestBlock;
	OutStandMeters = BestStand;
	return true;
}

void AOSRMSDigManager::ReleaseTarget(const FOSRMSBlockCoord& Block)
{
	Claimed.Remove(Block);
	Pending.Remove(Block);
	Available.Remove(Block);
	Slices.Remove(Block);
}

void AOSRMSDigManager::OnBlockDug(const FOSRMSBlockCoord& Block)
{
	Claimed.Remove(Block);
	Pending.Remove(Block);
	Available.Remove(Block);
	Slices.Remove(Block);
	++OSRMSGetDevCounters().BlocksDug;
	++TotalDug;
	DirtyBlocks.Add(Block);

	// The neighbours of a dug block now have a free face.
	for (const FIntVector& Dir : GDirections)
	{
		const FOSRMSBlockCoord Neighbour(Block.X + Dir.X, Block.Y + Dir.Y, Block.Z + Dir.Z);
		if (Pending.Contains(Neighbour) && !Claimed.Contains(Neighbour))
		{
			Available.Add(Neighbour);
		}
	}
}

bool AOSRMSDigManager::IsExposed(const FOSRMSBlockCoord& Block) const
{
	const FOSRMSVoxelWorld& World = OSRMSGetDebugVoxelWorld();
	for (const FIntVector& Dir : GDirections)
	{
		const FOSRMSBlockCoord Neighbour(Block.X + Dir.X, Block.Y + Dir.Y, Block.Z + Dir.Z);
		if (World.GetBlockState(Neighbour) != EOSRMSBlockState::Solid)
		{
			return true;
		}
	}
	return false;
}

void AOSRMSDigManager::RebuildAvailable()
{
	Available.Reset();
	for (const FOSRMSBlockCoord& Block : Pending)
	{
		if (!Claimed.Contains(Block) && IsExposed(Block))
		{
			Available.Add(Block);
		}
	}
	LastAvailableRebuildSeconds = FPlatformTime::Seconds();
}

void AOSRMSDigManager::MaybeRebuildAvailable()
{
	if (Available.Num() > 0 || Pending.Num() <= Claimed.Num())
	{
		return;
	}
	if (FPlatformTime::Seconds() - LastAvailableRebuildSeconds < 1.0)
	{
		return;
	}
	RebuildAvailable();
}

bool AOSRMSDigManager::FindBestTarget(const TSet<FOSRMSBlockCoord>& Source, const FVector& FromMeters, FOSRMSBlockCoord& OutBlock, FVector& OutStandMeters, double& OutDistance, TArray<FOSRMSBlockCoord>* OutStale) const
{
	const FOSRMSVoxelWorld& World = OSRMSGetDebugVoxelWorld();
	double BestDistance = 1.0e30;
	int32 BestLayer = MIN_int32;
	int32 BestSlice = MAX_int32;
	bool bFound = false;

	for (const FOSRMSBlockCoord& Block : Source)
	{
		if (Claimed.Contains(Block))
		{
			if (OutStale)
			{
				OutStale->Add(Block);
			}
			continue;
		}
		if (OutStale && !Pending.Contains(Block))
		{
			OutStale->Add(Block);
			continue;
		}

		// Never dig away the support of a block that still has to be dug. A buried block above does not count,
		// because it can only be reached after the blocks below it are gone.
		const FIntVector Up = UpAxisOf(Block);
		const FOSRMSBlockCoord Above(Block.X + Up.X, Block.Y + Up.Y, Block.Z + Up.Z);
		if (Pending.Contains(Above) && (Claimed.Contains(Above) || IsExposed(Above)))
		{
			continue;
		}

		// Front slices go first, then higher layers; within one layer the nearest block.
		const int32 Slice = Slices.FindRef(Block);
		const int32 Layer = Block.X * Up.X + Block.Y * Up.Y + Block.Z * Up.Z;
		if (Slice > BestSlice || (Slice == BestSlice && Layer < BestLayer))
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
			if (Slice < BestSlice || Layer > BestLayer || Distance < BestDistance)
			{
				BestSlice = Slice;
				BestLayer = Layer;
				BestDistance = Distance;
				OutBlock = Block;
				OutStandMeters = Stand;
				bFound = true;
			}
		}
	}
	OutDistance = BestDistance;
	return bFound;
}

void AOSRMSDigManager::Deliver(const int32* Amounts)
{
	int64 Sum = 0;
	for (int32 i = 0; i < OSRMSVoxelConstants::ResourceCount; ++i)
	{
		StockE[i] += Amounts[i];
		Sum += Amounts[i];
	}
	OSRMSGetDevCounters().DeliveredE += Sum;
	++OSRMSGetDevCounters().Deliveries;
	if (CVarLogDeliveries.GetValueOnGameThread() != 0)
	{
		UE_LOG(LogOSRMSVoxel, Log, TEXT("Delivery: %lld E"), Sum);
	}
}

int32 AOSRMSDigManager::TakeRockForStoneComposite(int32 Amount)
{
	const int32 RockIndex = int32(EOSRMSResource::Rock);
	const int32 SilicateIndex = int32(EOSRMSResource::SilicateRock);

	const int64 FromRock = FMath::Min<int64>(StockE[RockIndex], Amount);
	StockE[RockIndex] -= FromRock;

	const int64 FromSilicate = FMath::Min<int64>(StockE[SilicateIndex], int64(Amount) - FromRock);
	StockE[SilicateIndex] -= FromSilicate;

	return int32(FromRock + FromSilicate);
}

void AOSRMSDigManager::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	FOSRMSDevTimer DevTimer(OSRMSGetDevCounters().ManagerTickSeconds);

	UWorld* World = GetWorld();
	if (!World || DirtyBlocks.Num() == 0)
	{
		return;
	}

	TArray<FOSRMSBlockCoord> Dirty = MoveTemp(DirtyBlocks);
	DirtyBlocks.Reset();
	if (OSRMSDevIsolateNoChunkRebuild())
	{
		return;
	}

	// Rebuild every chunk within 3 blocks of a dug block, because the smooth surface reaches beyond the block itself.
	for (TActorIterator<AOSRMSVoxelDebugChunk> It(World); It; ++It)
	{
		for (const FOSRMSBlockCoord& B : Dirty)
		{
			if (It->OverlapsBlocks(FOSRMSBlockCoord(B.X - 3, B.Y - 3, B.Z - 3), FOSRMSBlockCoord(B.X + 3, B.Y + 3, B.Z + 3)))
			{
				It->Rebuild();
				++OSRMSGetDevCounters().ChunkRebuilds;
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
			if (DiggerCount <= 10)
			{
				const FVector P = It->GetPositionMeters();
				UE_LOG(LogOSRMSVoxel, Log, TEXT("  Digger %d: %s, load %d E, position (%.1f, %.1f, %.1f)"),
					DiggerCount, It->GetStateText(), It->GetLoadTotal(), P.X, P.Y, P.Z);
			}
		}
		if (DiggerCount > 10)
		{
			UE_LOG(LogOSRMSVoxel, Log, TEXT("  (only the first 10 of %d Diggers are listed)"), DiggerCount);
		}
	}

	int64 Total = 0;
	FString StockText;
	for (int32 i = 0; i < OSRMSVoxelConstants::ResourceCount; ++i)
	{
		Total += StockE[i];
		StockText += FString::Printf(TEXT("%s %lld E%s"), OSRMSGetResourceName(i), StockE[i],
			(i + 1 < OSRMSVoxelConstants::ResourceCount) ? TEXT(", ") : TEXT(""));
	}
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Diggers: %d | pending blocks: %d (claimed %d) | dug: %d | time scale %.0fx"),
		DiggerCount, Pending.Num(), Claimed.Num(), TotalDug, TimeScale);
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Stock: %s | total %lld E"), *StockText, Total);
}