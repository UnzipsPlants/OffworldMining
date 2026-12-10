#include "OSRMSVoxelWorld.h"
#include "OSRMSVoxelFarShell.h"
#include "HAL/IConsoleManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"

#if WITH_EDITOR
#include "Editor.h"
#include "LevelEditorViewport.h"
#endif

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelFarShow(
	TEXT("OSRMS.Voxel.FarShow"),
	TEXT("Shows the far view of the whole asteroid. Usage: OSRMS.Voxel.FarShow [segments, even number 32 to 360, default 160]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			const int32 Segments = Args.Num() > 0 ? FCString::Atoi(*Args[0]) : 160;
			if (Segments < 32 || Segments > 360 || (Segments % 2) != 0)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Segments must be an even number between 32 and 360."));
				return;
			}

			AOSRMSVoxelFarShell* Shell = nullptr;
			for (TActorIterator<AOSRMSVoxelFarShell> It(World); It; ++It)
			{
				Shell = *It;
				break;
			}
			if (!Shell)
			{
				FActorSpawnParameters Params;
				Params.ObjectFlags |= RF_Transient;
				Shell = World->SpawnActor<AOSRMSVoxelFarShell>(OSRMSAsteroidCentreWorldCm(), FRotator::ZeroRotator, Params);
			}
			if (!Shell)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("The shell could not be created."));
				return;
			}
			// The radius of 5000 m matches the world from OSRMSGetDebugVoxelWorld().
			Shell->Build(OSRMSGetDebugVoxelWorld(), Segments);
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelFarHide(
	TEXT("OSRMS.Voxel.FarHide"),
	TEXT("Removes the far view."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			TArray<AOSRMSVoxelFarShell*> ToDestroy;
			for (TActorIterator<AOSRMSVoxelFarShell> It(World); It; ++It)
			{
				ToDestroy.Add(*It);
			}
			for (AOSRMSVoxelFarShell* Shell : ToDestroy)
			{
				Shell->Destroy();
			}
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Far view removed."));
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelViewAltitude(
	TEXT("OSRMS.Voxel.ViewAltitude"),
	TEXT("Moves the editor camera above the surface. Usage: OSRMS.Voxel.ViewAltitude [altitude in meters] [downward view angle in degrees, -90 to 0, default -45]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
#if WITH_EDITOR
			if (!World || !GEditor) { return; }
			if (Args.Num() < 1)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Enter an altitude in meters."));
				return;
			}
			const double Altitude = FMath::Clamp(FCString::Atod(*Args[0]), 1.0, 100000.0);
			const double Pitch = FMath::Clamp(Args.Num() > 1 ? FCString::Atod(*Args[1]) : -45.0, -90.0, 0.0);

			FLevelEditorViewportClient* Client = GCurrentLevelEditingViewportClient;
			if (!Client)
			{
				const TArray<FLevelEditorViewportClient*>& Clients = GEditor->GetLevelViewportClients();
				if (Clients.Num() > 0) { Client = Clients[0]; }
			}
			if (!Client)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("No editor viewport found. Click in the viewport first."));
				return;
			}
			Client->SetViewLocation(FVector(0.0, 0.0, Altitude * 100.0));
			Client->SetViewRotation(FRotator(Pitch, 0.0, 0.0));
			Client->Invalidate();
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Camera at %.0f m altitude, view angle %.0f degrees."), Altitude, Pitch);
#else
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("This command only works in the editor."));
#endif
		}));