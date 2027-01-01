#include "OSRMSStartZone.h"
#include "OSRMSDigManager.h"
#include "OSRMSRobotPlaceholder.h"
#include "OSRMSVoxelWorld.h"
#include "HAL/IConsoleManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"

#if WITH_EDITOR
#include "Editor.h"
#include "LevelEditorViewport.h"
#endif

namespace
{
	AOSRMSStartZone* FindZone(UWorld* World)
	{
		for (TActorIterator<AOSRMSStartZone> It(World); It; ++It)
		{
			return *It;
		}
		return nullptr;
	}
}

static FAutoConsoleCommandWithWorldAndArgs GOSRMSStartPlace(
	TEXT("OSRMS.Start.Place"),
	TEXT("Places the HIVE start zone on top of the asteroid: HIVE model, Digger, Builder placeholder and the protected area."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }

			AOSRMSStartZone* Zone = FindZone(World);
			if (!Zone)
			{
				FActorSpawnParameters Params;
				Params.ObjectFlags |= RF_Transient;
				Zone = World->SpawnActor<AOSRMSStartZone>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
			}
			if (!Zone || !Zone->Place())
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("The start zone could not be placed."));
				return;
			}

#if WITH_EDITOR
			// In the editor, move the viewport camera so the start zone is in view.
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
					const FVector Target = OSRMSAsteroidCentreWorldCm() + Zone->GetHiveCentreMeters() * 100.0;
					const FVector CameraPosition = Target + Zone->GetUpDirection() * 2500.0 - Zone->GetForwardDirection() * 3000.0;
					Client->SetViewLocation(CameraPosition);
					Client->SetViewRotation((Target - CameraPosition).Rotation());
					Client->Invalidate();
				}
			}
#endif
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSStartRemove(
	TEXT("OSRMS.Start.Remove"),
	TEXT("Removes the start zone, its robots and the protected area."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			if (AOSRMSStartZone* Zone = FindZone(World))
			{
				Zone->Clear();
				Zone->Destroy();
				UE_LOG(LogOSRMSVoxel, Log, TEXT("Start zone removed."));
			}
			else
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("No start zone placed. Use OSRMS.Start.Place."));
			}
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSStartStatus(
	TEXT("OSRMS.Start.Status"),
	TEXT("Shows the position and settings of the start zone."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }
			if (AOSRMSStartZone* Zone = FindZone(World))
			{
				Zone->LogStatus();
			}
			else
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("No start zone placed. Use OSRMS.Start.Place."));
			}
		}));

static FAutoConsoleCommand GOSRMSVoxelTestProtection(
	TEXT("OSRMS.Voxel.TestProtection"),
	TEXT("Runs the checks of the protected boxes."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			int32 Passed = 0;
			int32 Failed = 0;
			auto Check = [&](bool bOk, const TCHAR* Name)
				{
					if (bOk) { ++Passed; UE_LOG(LogOSRMSVoxel, Log, TEXT("PASS: %s"), Name); }
					else { ++Failed; UE_LOG(LogOSRMSVoxel, Error, TEXT("FAIL: %s"), Name); }
				};

			FOSRMSVoxelWorld Test(5000.0, 1, 0.12);
			FOSRMSProtectedBox Box;
			Box.Centre = FVector(0.0, 0.0, 4998.5);
			Box.HalfExtents = FVector(2.0, 2.0, 2.0);
			Test.AddProtectedBox(Box);

			Check(Test.GetProtectedBoxCount() == 1, TEXT("A protected box is registered"));
			Check(Test.IsProtected(FOSRMSBlockCoord(0, 0, 4998)), TEXT("A block inside the box is protected"));
			Check(!Test.IsProtected(FOSRMSBlockCoord(10, 0, 4998)), TEXT("A block outside the box is not protected"));
			Check(!Test.RemoveBlock(FOSRMSBlockCoord(0, 0, 4998)), TEXT("A protected block cannot be removed"));
			Check(Test.GetBlockState(FOSRMSBlockCoord(0, 0, 4998)) == EOSRMSBlockState::Solid, TEXT("A protected block stays Solid"));
			Check(Test.RemoveBlock(FOSRMSBlockCoord(10, 0, 4998)), TEXT("A block outside the box can be removed"));

			Test.ClearProtectedBoxes();
			Check(Test.RemoveBlock(FOSRMSBlockCoord(0, 0, 4998)), TEXT("After clearing, the block can be removed"));

			UE_LOG(LogOSRMSVoxel, Log, TEXT("Test finished: %d passed, %d failed"), Passed, Failed);
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSStartTest(
	TEXT("OSRMS.Start.Test"),
	TEXT("Runs the checks of the placed start zone. Place it first with OSRMS.Start.Place."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) { return; }

			int32 Passed = 0;
			int32 Failed = 0;
			auto Check = [&](bool bOk, const TCHAR* Name)
				{
					if (bOk) { ++Passed; UE_LOG(LogOSRMSVoxel, Log, TEXT("PASS: %s"), Name); }
					else { ++Failed; UE_LOG(LogOSRMSVoxel, Error, TEXT("FAIL: %s"), Name); }
				};

			AOSRMSStartZone* Zone = FindZone(World);
			Check(Zone && Zone->IsPlaced(), TEXT("The start zone is placed"));
			if (!Zone || !Zone->IsPlaced())
			{
				UE_LOG(LogOSRMSVoxel, Log, TEXT("Test finished: %d passed, %d failed"), Passed, Failed);
				return;
			}

			FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
			const FVector Centre = Zone->GetHiveCentreMeters();
			Check(Voxel.GetProtectedBoxCount() == 1, TEXT("Exactly one protected box exists"));

			int32 HiveCount = 0, BuilderCount = 0;
			for (TActorIterator<AActor> It(World); It; ++It)
			{
				if (It->ActorHasTag(TEXT("OSRMSHive"))) { ++HiveCount; }
			}
			for (TActorIterator<AOSRMSRobotPlaceholder> It(World); It; ++It)
			{
				if (It->RobotRole == TEXT("Builder")) { ++BuilderCount; }
			}
			Check(HiveCount == 1 && BuilderCount == 1, TEXT("One HIVE and one Builder placeholder exist"));

			const FOSRMSBlockCoord Below = FOSRMSVoxelWorld::WorldMetersToBlock(Centre - Zone->GetUpDirection() * (Zone->GetHiveHeightMeters() * 0.5 + 1.0));
			Check(Voxel.GetBlockState(Below) == EOSRMSBlockState::Solid, TEXT("The block under the HIVE is Solid"));
			Check(Voxel.IsProtected(Below), TEXT("The block under the HIVE is protected"));
			Check(!Voxel.RemoveBlock(Below), TEXT("The block under the HIVE cannot be removed"));

			const FOSRMSBlockCoord Away = FOSRMSVoxelWorld::WorldMetersToBlock(Centre + Zone->GetForwardDirection() * 20.0 - Zone->GetUpDirection() * 2.0);
			Check(!Voxel.IsProtected(Away), TEXT("A block 20 m in front of the HIVE is not protected"));

			if (AOSRMSDigManager* Manager = [&]() -> AOSRMSDigManager* { for (TActorIterator<AOSRMSDigManager> It(World); It; ++It) { return *It; } return nullptr; }())
			{
				int32 Skipped = 0;
				const int32 Added = Manager->AddVolume(Below, FIntVector(2, 2, 1), &Skipped);
				Check(Added == 0 && Skipped > 0, TEXT("A dig order under the HIVE adds nothing and skips protected blocks"));
				Check(FVector::Dist(Manager->GetDropoffMeters(), Zone->GetDropoffMeters()) < 0.01, TEXT("The drop-off point of the Digger is in front of the HIVE"));
			}
			else
			{
				Check(false, TEXT("The dig manager exists"));
			}

			UE_LOG(LogOSRMSVoxel, Log, TEXT("Test finished: %d passed, %d failed"), Passed, Failed);
		}));