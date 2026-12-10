#include "OSRMSVoxelStreamer.h"
#include "OSRMSVoxelDebugChunk.h"
#include "OSRMSVoxelMesher.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"

#if WITH_EDITOR
#include "Editor.h"
#include "LevelEditorViewport.h"
#endif

namespace
{
	int32 ChebyshevDistance(const FOSRMSChunkCoord& A, const FOSRMSChunkCoord& B)
	{
		return FMath::Max3(FMath::Abs(A.X - B.X), FMath::Abs(A.Y - B.Y), FMath::Abs(A.Z - B.Z));
	}

	int64 DistanceSquared(const FOSRMSChunkCoord& A, const FOSRMSChunkCoord& B)
	{
		const int64 Dx = A.X - B.X;
		const int64 Dy = A.Y - B.Y;
		const int64 Dz = A.Z - B.Z;
		return Dx * Dx + Dy * Dy + Dz * Dz;
	}
}

AOSRMSVoxelStreamer::AOSRMSVoxelStreamer()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	PrimaryActorTick.TickInterval = 0.1f;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

void AOSRMSVoxelStreamer::Configure(int32 InRadiusChunks, int32 InMaxBuildsPerTick)
{
	RadiusChunks = InRadiusChunks;
	MaxBuildsPerTick = InMaxBuildsPerTick;
	LastCameraChunk = FOSRMSChunkCoord(MAX_int32, MAX_int32, MAX_int32);
}

bool AOSRMSVoxelStreamer::GetCameraWorldCm(FVector& OutLocation) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}

	if (World->IsGameWorld())
	{
		APlayerController* PC = World->GetFirstPlayerController();
		if (PC && PC->PlayerCameraManager)
		{
			OutLocation = PC->PlayerCameraManager->GetCameraLocation();
			return true;
		}
		return false;
	}

#if WITH_EDITOR
	FLevelEditorViewportClient* Client = GCurrentLevelEditingViewportClient;
	if (!Client && GEditor)
	{
		const TArray<FLevelEditorViewportClient*>& Clients = GEditor->GetLevelViewportClients();
		if (Clients.Num() > 0)
		{
			Client = Clients[0];
		}
	}
	if (Client)
	{
		OutLocation = Client->GetViewLocation();
		return true;
	}
#endif
	return false;
}

void AOSRMSVoxelStreamer::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	FVector CameraCm;
	if (!GetCameraWorldCm(CameraCm))
	{
		return;
	}

	const FVector CameraMeters = (CameraCm - OSRMSAsteroidCentreWorldCm()) / 100.0;
	const FOSRMSChunkCoord CameraChunk = FOSRMSChunkCoord::FromBlock(FOSRMSVoxelWorld::WorldMetersToBlock(CameraMeters));

	TimeSinceScan += DeltaSeconds;
	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	const bool bScanDue = TimeSinceScan >= 0.5f
		|| !(CameraChunk == LastCameraChunk)
		|| Voxel.GetEditVersion() != LastScanVersion;

	if (bScanDue)
	{
		Scan(CameraChunk);
	}
	BuildPending();
}

void AOSRMSVoxelStreamer::Scan(const FOSRMSChunkCoord& CameraChunk)
{
	TimeSinceScan = 0.0f;
	LastCameraChunk = CameraChunk;
	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	LastScanVersion = Voxel.GetEditVersion();

	// Unload chunks that are too far from the camera.
	TArray<FOSRMSChunkCoord> ToUnload;
	for (const TPair<FOSRMSChunkCoord, TWeakObjectPtr<AOSRMSVoxelDebugChunk>>& Pair : Loaded)
	{
		if (ChebyshevDistance(Pair.Key, CameraChunk) > RadiusChunks + 1)
		{
			ToUnload.Add(Pair.Key);
		}
	}
	for (const FOSRMSChunkCoord& Key : ToUnload)
	{
		if (AOSRMSVoxelDebugChunk* Chunk = Loaded[Key].Get())
		{
			Chunk->Destroy();
		}
		Loaded.Remove(Key);
		++TotalUnloaded;
	}

	// Forget the "no faces" chunks that are too far away.
	TArray<FOSRMSChunkCoord> NoFacesFar;
	for (const TPair<FOSRMSChunkCoord, int32>& Pair : NoFaces)
	{
		if (ChebyshevDistance(Pair.Key, CameraChunk) > RadiusChunks + 1)
		{
			NoFacesFar.Add(Pair.Key);
		}
	}
	for (const FOSRMSChunkCoord& Key : NoFacesFar)
	{
		NoFaces.Remove(Key);
	}

	// Collect the chunks around the camera that still need to be built.
	Pending.Reset();
	for (int32 Dx = -RadiusChunks; Dx <= RadiusChunks; ++Dx)
	{
		for (int32 Dy = -RadiusChunks; Dy <= RadiusChunks; ++Dy)
		{
			for (int32 Dz = -RadiusChunks; Dz <= RadiusChunks; ++Dz)
			{
				const FOSRMSChunkCoord Candidate(CameraChunk.X + Dx, CameraChunk.Y + Dy, CameraChunk.Z + Dz);
				if (Loaded.Contains(Candidate))
				{
					continue;
				}
				if (const int32* Version = NoFaces.Find(Candidate))
				{
					if (*Version == LastScanVersion)
					{
						continue;
					}
				}
				if (Voxel.ClassifyChunk(Candidate) != EOSRMSChunkClass::Mixed)
				{
					continue;
				}
				Pending.Add(Candidate);
			}
		}
	}

	// Farthest first, so Pop() always returns the nearest chunk.
	Pending.Sort([&CameraChunk](const FOSRMSChunkCoord& A, const FOSRMSChunkCoord& B)
		{
			return DistanceSquared(A, CameraChunk) > DistanceSquared(B, CameraChunk);
		});
}

void AOSRMSVoxelStreamer::BuildPending()
{
	if (Pending.Num() == 0)
	{
		return;
	}

	const double Start = FPlatformTime::Seconds();
	int32 Built = 0;
	while (Pending.Num() > 0 && Built < MaxBuildsPerTick)
	{
		const FOSRMSChunkCoord Next = Pending.Pop();
		if (Loaded.Contains(Next))
		{
			continue;
		}
		BuildChunk(Next);
		++Built;
	}

	const double Ms = (FPlatformTime::Seconds() - Start) * 1000.0;
	MaxTickBuildMs = FMath::Max(MaxTickBuildMs, Ms);
}

void AOSRMSVoxelStreamer::BuildChunk(const FOSRMSChunkCoord& Chunk)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	const FOSRMSBlockCoord Min = Chunk.MinBlock();
	const FIntVector Size(OSRMSVoxelConstants::ChunkSize, OSRMSVoxelConstants::ChunkSize, OSRMSVoxelConstants::ChunkSize);

	const FOSRMSMeshData Data = OSRMSVoxelMesher::BuildSurface(Voxel, Min, Size);
	if (Data.FaceCount == 0)
	{
		NoFaces.Add(Chunk, Voxel.GetEditVersion());
		return;
	}

	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AOSRMSVoxelDebugChunk* Actor = World->SpawnActor<AOSRMSVoxelDebugChunk>(OSRMSBlockToWorldCm(Min), FRotator::ZeroRotator, Params);
	if (!Actor)
	{
		return;
	}
	Actor->ApplyMesh(Data, Min, Size);
	Loaded.Add(Chunk, Actor);
	++TotalBuilt;
}

void AOSRMSVoxelStreamer::UnloadAll()
{
	for (TPair<FOSRMSChunkCoord, TWeakObjectPtr<AOSRMSVoxelDebugChunk>>& Pair : Loaded)
	{
		if (AOSRMSVoxelDebugChunk* Chunk = Pair.Value.Get())
		{
			Chunk->Destroy();
		}
	}
	Loaded.Empty();
	NoFaces.Empty();
	Pending.Empty();
}

void AOSRMSVoxelStreamer::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	UnloadAll();
	Super::EndPlay(EndPlayReason);
}

void AOSRMSVoxelStreamer::LogStats() const
{
	int32 Faces = 0;
	for (const TPair<FOSRMSChunkCoord, TWeakObjectPtr<AOSRMSVoxelDebugChunk>>& Pair : Loaded)
	{
		if (const AOSRMSVoxelDebugChunk* Chunk = Pair.Value.Get())
		{
			Faces += Chunk->GetFaceCount();
		}
	}

	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	UE_LOG(LogOSRMSVoxel, Log,
		TEXT("Stream: %d chunks loaded (%d faces), %d queued, %d built in total, %d unloaded, longest build time per tick %.1f ms, edit memory %llu bytes"),
		Loaded.Num(), Faces, Pending.Num(), TotalBuilt, TotalUnloaded, MaxTickBuildMs, uint64(Voxel.GetEditMemoryBytes()));
}