#include "OSRMSVoxelWorld.h"
#include "OSRMSVoxelDebugChunk.h"
#include "OSRMSVoxelStreamer.h"
#include "HAL/IConsoleManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"

#if WITH_EDITOR
#include "Editor.h"
#include "LevelEditorViewport.h"
#endif

namespace
{
	bool ParseInts(const TArray<FString>& Args, int32 Count, TArray<int32>& Out)
	{
		if (Args.Num() < Count)
		{
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("Verwacht %d hele getallen."), Count);
			return false;
		}
		Out.Reset();
		for (int32 i = 0; i < Count; ++i)
		{
			Out.Add(FCString::Atoi(*Args[i]));
		}
		return true;
	}

	bool SizeIsValid(int32 Sx, int32 Sy, int32 Sz, int64 MaxVolume)
	{
		return Sx > 0 && Sy > 0 && Sz > 0 && (int64(Sx) * Sy * Sz) <= MaxVolume;
	}

	bool RaycastSolid(const FOSRMSVoxelWorld& World, const FVector& OriginMeters, const FVector& Direction, double MaxMeters, FOSRMSBlockCoord& OutHit)
	{
		const double Step = 0.05;
		for (double T = 0.0; T <= MaxMeters; T += Step)
		{
			const FOSRMSBlockCoord Coord = FOSRMSVoxelWorld::WorldMetersToBlock(OriginMeters + Direction * T);
			if (World.GetBlockState(Coord) == EOSRMSBlockState::Solid)
			{
				OutHit = Coord;
				return true;
			}
		}
		return false;
	}
}

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelSpawnChunk(
	TEXT("OSRMS.Voxel.SpawnChunk"),
	TEXT("Toont een gebied. Gebruik: OSRMS.Voxel.SpawnChunk MinX MinY MinZ GrootteX GrootteY GrootteZ"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			TArray<int32> V;
			if (!World || !ParseInts(Args, 6, V)) { return; }
			if (!SizeIsValid(V[3], V[4], V[5], 300000))
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Gebied te groot (maximaal 300.000 blokken)."));
				return;
			}

			const FOSRMSBlockCoord Min(V[0], V[1], V[2]);
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transient;
			AOSRMSVoxelDebugChunk* Chunk = World->SpawnActor<AOSRMSVoxelDebugChunk>(OSRMSBlockToWorldCm(Min), FRotator::ZeroRotator, Params);
			if (!Chunk)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Chunk kon niet worden gemaakt."));
				return;
			}
			Chunk->BuildFromWorld(OSRMSGetDebugVoxelWorld(), Min, FIntVector(V[3], V[4], V[5]));
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Chunk gebouwd: %d vlakken"), Chunk->GetFaceCount());
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelClearChunks(
	TEXT("OSRMS.Voxel.ClearChunks"),
	TEXT("Verwijdert alle getoonde chunks."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			TArray<AOSRMSVoxelDebugChunk*> ToDestroy;
			for (TActorIterator<AOSRMSVoxelDebugChunk> It(World); It; ++It)
			{
				ToDestroy.Add(*It);
			}
			for (AOSRMSVoxelDebugChunk* Chunk : ToDestroy)
			{
				Chunk->Destroy();
			}
			UE_LOG(LogOSRMSVoxel, Log, TEXT("%d chunks verwijderd."), ToDestroy.Num());
		}));

static FAutoConsoleCommand GOSRMSVoxelRemoveBox(
	TEXT("OSRMS.Voxel.RemoveBox"),
	TEXT("Verwijdert een kubus blokken. Gebruik: OSRMS.Voxel.RemoveBox MinX MinY MinZ GrootteX GrootteY GrootteZ"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			TArray<int32> V;
			if (!ParseInts(Args, 6, V)) { return; }
			if (!SizeIsValid(V[3], V[4], V[5], 1000000))
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Gebied te groot (maximaal 1.000.000 blokken)."));
				return;
			}

			FOSRMSVoxelWorld& World = OSRMSGetDebugVoxelWorld();
			int32 Removed = 0;
			for (int32 X = V[0]; X < V[0] + V[3]; ++X)
			{
				for (int32 Y = V[1]; Y < V[1] + V[4]; ++Y)
				{
					for (int32 Z = V[2]; Z < V[2] + V[5]; ++Z)
					{
						if (World.RemoveBlock(FOSRMSBlockCoord(X, Y, Z))) { ++Removed; }
					}
				}
			}
			UE_LOG(LogOSRMSVoxel, Log, TEXT("%d blokken verwijderd."), Removed);
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelDigView(
	TEXT("OSRMS.Voxel.DigView"),
	TEXT("Graaft waar de editorcamera naartoe kijkt. Gebruik: OSRMS.Voxel.DigView [straal in meters, standaard 0.5] [maximale afstand in meters, standaard 200]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
#if WITH_EDITOR
			if (!World || !GEditor) { return; }

			const double Radius = Args.Num() > 0 ? FCString::Atod(*Args[0]) : 0.5;
			const double MaxDistance = Args.Num() > 1 ? FCString::Atod(*Args[1]) : 200.0;
			if (Radius < 0.5 || Radius > 10.0)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Straal moet tussen 0,5 en 10 meter liggen."));
				return;
			}

			FLevelEditorViewportClient* Client = GCurrentLevelEditingViewportClient;
			if (!Client)
			{
				const TArray<FLevelEditorViewportClient*>& Clients = GEditor->GetLevelViewportClients();
				if (Clients.Num() > 0) { Client = Clients[0]; }
			}
			if (!Client)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Geen editorviewport gevonden. Klik eerst in het viewport."));
				return;
			}

			AOSRMSVoxelDebugChunk* AnyChunk = nullptr;
			for (TActorIterator<AOSRMSVoxelDebugChunk> It(World); It; ++It)
			{
				AnyChunk = *It;
				break;
			}
			if (!AnyChunk)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Geen chunk aanwezig. Gebruik eerst SpawnChunk of StreamStart."));
				return;
			}

			const FVector OriginMeters = AnyChunk->WorldCmToAsteroidMeters(Client->GetViewLocation());
			const FVector Direction = Client->GetViewRotation().Vector();

			FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
			FOSRMSBlockCoord Hit;
			if (!RaycastSolid(Voxel, OriginMeters, Direction, MaxDistance, Hit))
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Niets geraakt binnen %.0f m."), MaxDistance);
				return;
			}

			const int32 R = FMath::CeilToInt32(Radius);
			const FVector HitCentre(double(Hit.X) + 0.5, double(Hit.Y) + 0.5, double(Hit.Z) + 0.5);
			int32 Removed = 0;
			for (int32 Dx = -R; Dx <= R; ++Dx)
			{
				for (int32 Dy = -R; Dy <= R; ++Dy)
				{
					for (int32 Dz = -R; Dz <= R; ++Dz)
					{
						const FOSRMSBlockCoord Coord(Hit.X + Dx, Hit.Y + Dy, Hit.Z + Dz);
						const FVector Centre(double(Coord.X) + 0.5, double(Coord.Y) + 0.5, double(Coord.Z) + 0.5);
						if (FVector::DistSquared(Centre, HitCentre) <= Radius * Radius && Voxel.RemoveBlock(Coord))
						{
							++Removed;
						}
					}
				}
			}
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Gegraven: %d blokken rond blok (%d,%d,%d)."), Removed, Hit.X, Hit.Y, Hit.Z);

			const FOSRMSBlockCoord BoxMin(Hit.X - R - 3, Hit.Y - R - 3, Hit.Z - R - 3);
			const FOSRMSBlockCoord BoxMax(Hit.X + R + 3, Hit.Y + R + 3, Hit.Z + R + 3);
			int32 Rebuilt = 0;
			for (TActorIterator<AOSRMSVoxelDebugChunk> It(World); It; ++It)
			{
				if (It->OverlapsBlocks(BoxMin, BoxMax))
				{
					It->Rebuild();
					++Rebuilt;
				}
			}
			UE_LOG(LogOSRMSVoxel, Log, TEXT("%d chunks opnieuw opgebouwd."), Rebuilt);
#else
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("Dit commando werkt alleen in de editor."));
#endif
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelStreamStart(
	TEXT("OSRMS.Voxel.StreamStart"),
	TEXT("Start het laden en ontladen van chunks rond de camera. Gebruik: OSRMS.Voxel.StreamStart [straal in chunks, standaard 4] [maximaal aantal bouwacties per tick, standaard 2]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }

			const int32 Radius = Args.Num() > 0 ? FCString::Atoi(*Args[0]) : 4;
			const int32 Builds = Args.Num() > 1 ? FCString::Atoi(*Args[1]) : 2;
			if (Radius < 1 || Radius > 8 || Builds < 1 || Builds > 16)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Straal moet 1 tot 8 zijn en bouwacties 1 tot 16."));
				return;
			}

			AOSRMSVoxelStreamer* Streamer = nullptr;
			for (TActorIterator<AOSRMSVoxelStreamer> It(World); It; ++It)
			{
				Streamer = *It;
				break;
			}
			if (!Streamer)
			{
				FActorSpawnParameters Params;
				Params.ObjectFlags |= RF_Transient;
				Streamer = World->SpawnActor<AOSRMSVoxelStreamer>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
			}
			if (!Streamer)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Streamer kon niet worden gemaakt."));
				return;
			}
			Streamer->Configure(Radius, Builds);

#if WITH_EDITOR
			if (!World->IsGameWorld() && GEditor)
			{
				FLevelEditorViewportClient* Client = GCurrentLevelEditingViewportClient;
				if (!Client)
				{
					const TArray<FLevelEditorViewportClient*>& Clients = GEditor->GetLevelViewportClients();
					if (Clients.Num() > 0) { Client = Clients[0]; }
				}
				if (Client)
				{
					Client->SetViewLocation(FVector(0.0, 0.0, 3000.0));
					Client->SetViewRotation(FRotator(-30.0, 0.0, 0.0));
					Client->Invalidate();
				}
			}
#endif
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Streaming gestart: straal %d chunks, %d bouwacties per tick."), Radius, Builds);
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelStreamStop(
	TEXT("OSRMS.Voxel.StreamStop"),
	TEXT("Stopt het streamen en verwijdert alle geladen chunks."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			TArray<AOSRMSVoxelStreamer*> ToDestroy;
			for (TActorIterator<AOSRMSVoxelStreamer> It(World); It; ++It)
			{
				ToDestroy.Add(*It);
			}
			for (AOSRMSVoxelStreamer* Streamer : ToDestroy)
			{
				Streamer->UnloadAll();
				Streamer->Destroy();
			}
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Streaming gestopt."));
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelStreamStats(
	TEXT("OSRMS.Voxel.StreamStats"),
	TEXT("Toont de status van het streamen."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			for (TActorIterator<AOSRMSVoxelStreamer> It(World); It; ++It)
			{
				It->LogStats();
				return;
			}
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("Geen streamer actief. Gebruik OSRMS.Voxel.StreamStart."));
		}));