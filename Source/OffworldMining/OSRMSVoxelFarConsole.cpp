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
	TEXT("Toont de verre weergave van de hele asteroide. Gebruik: OSRMS.Voxel.FarShow [segmenten, even getal 32 tot 360, standaard 160]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			const int32 Segments = Args.Num() > 0 ? FCString::Atoi(*Args[0]) : 160;
			if (Segments < 32 || Segments > 360 || (Segments % 2) != 0)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Segmenten moet een even getal tussen 32 en 360 zijn."));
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
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("De schil kon niet worden gemaakt."));
				return;
			}
			// De straal 5000 m komt overeen met de wereld uit OSRMSGetDebugVoxelWorld().
			Shell->Build(OSRMSGetDebugVoxelWorld(), Segments);
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelFarHide(
	TEXT("OSRMS.Voxel.FarHide"),
	TEXT("Verwijdert de verre weergave."),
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
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Verre weergave verwijderd."));
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelViewAltitude(
	TEXT("OSRMS.Voxel.ViewAltitude"),
	TEXT("Zet de editorcamera boven de rand. Gebruik: OSRMS.Voxel.ViewAltitude [hoogte in meters] [kijkhoek omlaag in graden, -90 tot 0, standaard -45]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
#if WITH_EDITOR
			if (!World || !GEditor) { return; }
			if (Args.Num() < 1)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Geef een hoogte in meters op."));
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
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Geen editorviewport gevonden. Klik eerst in het viewport."));
				return;
			}
			Client->SetViewLocation(FVector(0.0, 0.0, Altitude * 100.0));
			Client->SetViewRotation(FRotator(Pitch, 0.0, 0.0));
			Client->Invalidate();
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Camera op %.0f m hoogte, kijkhoek %.0f graden."), Altitude, Pitch);
#else
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("Dit commando werkt alleen in de editor."));
#endif
		}));