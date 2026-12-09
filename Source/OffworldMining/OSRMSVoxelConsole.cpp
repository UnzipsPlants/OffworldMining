#include "OSRMSVoxelWorld.h"
#include "HAL/IConsoleManager.h"

FOSRMSVoxelWorld& OSRMSGetDebugVoxelWorld()
{
	static FOSRMSVoxelWorld World(5000.0, 1, 0.12);
	return World;
}

namespace
{
	FOSRMSVoxelWorld& GetDebugWorld()
	{
		return OSRMSGetDebugVoxelWorld();
	}

	bool ParseCoord(const TArray<FString>& Args, FOSRMSBlockCoord& Out)
	{
		if (Args.Num() < 3)
		{
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("Gebruik: commando X Y Z (hele getallen in meters)"));
			return false;
		}
		Out = FOSRMSBlockCoord(FCString::Atoi(*Args[0]), FCString::Atoi(*Args[1]), FCString::Atoi(*Args[2]));
		return true;
	}

	const TCHAR* StateToText(EOSRMSBlockState State)
	{
		switch (State)
		{
		case EOSRMSBlockState::Outside: return TEXT("Outside");
		case EOSRMSBlockState::Solid:   return TEXT("Solid");
		default:                        return TEXT("Removed");
		}
	}
}

static FAutoConsoleCommand GOSRMSVoxelGet(
	TEXT("OSRMS.Voxel.Get"),
	TEXT("Toont toestand en samenstelling van een blok. Gebruik: OSRMS.Voxel.Get X Y Z"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			FOSRMSBlockCoord Coord;
			if (!ParseCoord(Args, Coord)) { return; }
			FOSRMSVoxelWorld& World = GetDebugWorld();
			const FOSRMSBlockComposition C = World.GetComposition(Coord);
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Blok (%d,%d,%d): %s | Rock %d, IronOre %d, Carbon %d, CopperOre %d, Uranium %d"),
				Coord.X, Coord.Y, Coord.Z, StateToText(World.GetBlockState(Coord)),
				int32(C.Rock), int32(C.IronOre), int32(C.Carbon), int32(C.CopperOre), int32(C.Uranium));
		}));

static FAutoConsoleCommand GOSRMSVoxelRemove(
	TEXT("OSRMS.Voxel.Remove"),
	TEXT("Verwijdert een blok. Gebruik: OSRMS.Voxel.Remove X Y Z"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			FOSRMSBlockCoord Coord;
			if (!ParseCoord(Args, Coord)) { return; }
			const bool bRemoved = GetDebugWorld().RemoveBlock(Coord);
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Blok (%d,%d,%d): %s"), Coord.X, Coord.Y, Coord.Z,
				bRemoved ? TEXT("verwijderd") : TEXT("niets verwijderd (buiten asteroide of al verwijderd)"));
		}));

static FAutoConsoleCommand GOSRMSVoxelStats(
	TEXT("OSRMS.Voxel.Stats"),
	TEXT("Toont het aantal verwijderde blokken en het geheugen van de wijzigingen."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			FOSRMSVoxelWorld& World = GetDebugWorld();
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Verwijderde blokken: %d, bewerkte chunks: %d, geheugen wijzigingen: %llu bytes"),
				World.GetRemovedCount(), World.GetEditedChunkCount(), uint64(World.GetEditMemoryBytes()));
		}));

static FAutoConsoleCommand GOSRMSVoxelTest(
	TEXT("OSRMS.Voxel.Test"),
	TEXT("Voert de automatische controles uit."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			int32 Passed = 0;
			int32 Failed = 0;
			auto Check = [&](bool bOk, const TCHAR* Name)
				{
					if (bOk) { ++Passed; UE_LOG(LogOSRMSVoxel, Log, TEXT("PASS: %s"), Name); }
					else { ++Failed; UE_LOG(LogOSRMSVoxel, Error, TEXT("FAIL: %s"), Name); }
				};

			FOSRMSVoxelWorld Test(5000.0, 1);
			Check(Test.GetBlockState(FOSRMSBlockCoord(0, 0, 0)) == EOSRMSBlockState::Solid, TEXT("Centrum is Solid"));
			Check(Test.GetBlockState(FOSRMSBlockCoord(6000, 0, 0)) == EOSRMSBlockState::Outside, TEXT("6000 m is Outside"));
			Check(Test.GetBlockState(FOSRMSBlockCoord(4999, 0, 0)) == EOSRMSBlockState::Solid, TEXT("Blok 4999 is Solid"));
			Check(Test.GetBlockState(FOSRMSBlockCoord(5000, 0, 0)) == EOSRMSBlockState::Outside, TEXT("Blok 5000 is Outside"));
			Check(Test.GetComposition(FOSRMSBlockCoord(10, 10, 10)).Sum() == 100, TEXT("Samenstelling telt op tot 100"));
			Check(FOSRMSVoxelWorld::WorldMetersToBlock(FVector(0.2, -0.2, 1.7)) == FOSRMSBlockCoord(0, -1, 1), TEXT("Meters naar blok"));

			const FOSRMSBlockCoord Target(10, 10, 10);
			Check(Test.RemoveBlock(Target), TEXT("Eerste verwijdering lukt"));
			Check(Test.GetBlockState(Target) == EOSRMSBlockState::Removed, TEXT("Blok is Removed"));
			Check(!Test.RemoveBlock(Target), TEXT("Tweede verwijdering mislukt"));
			Check(!Test.RemoveBlock(FOSRMSBlockCoord(6000, 0, 0)), TEXT("Buiten asteroide verwijderen mislukt"));
			Check(Test.GetRemovedCount() == 1, TEXT("Aantal verwijderd is 1"));

			FOSRMSVoxelWorld Bulk(5000.0, 1);
			const double Start = FPlatformTime::Seconds();
			int32 RemovedNow = 0;
			for (int32 X = 0; X < 100; ++X)
			{
				for (int32 Y = 0; Y < 100; ++Y)
				{
					for (int32 Z = 0; Z < 10; ++Z)
					{
						if (Bulk.RemoveBlock(FOSRMSBlockCoord(X, Y, Z))) { ++RemovedNow; }
					}
				}
			}
			const double Seconds = FPlatformTime::Seconds() - Start;
			Check(RemovedNow == 100000 && Bulk.GetRemovedCount() == 100000, TEXT("100.000 blokken verwijderd"));
			UE_LOG(LogOSRMSVoxel, Log, TEXT("100.000 verwijderingen: %.3f s, geheugen: %llu bytes, bewerkte chunks: %d"),
				Seconds, uint64(Bulk.GetEditMemoryBytes()), Bulk.GetEditedChunkCount());

			FOSRMSVoxelWorld Neg(5000.0, 1);
			Check(Neg.RemoveBlock(FOSRMSBlockCoord(-1, -1, -1)) && Neg.GetBlockState(FOSRMSBlockCoord(-1, -1, -1)) == EOSRMSBlockState::Removed, TEXT("Negatieve coordinaten werken"));
			Check(Neg.GetBlockState(FOSRMSBlockCoord(31, 31, 31)) == EOSRMSBlockState::Solid && Neg.GetBlockState(FOSRMSBlockCoord(-2, -1, -1)) == EOSRMSBlockState::Solid, TEXT("Buurblokken blijven Solid"));

			FOSRMSVoxelWorld FullChunk(5000.0, 1);
			int32 FullRemoved = 0;
			for (int32 X = 0; X < 32; ++X)
			{
				for (int32 Y = 0; Y < 32; ++Y)
				{
					for (int32 Z = 0; Z < 32; ++Z)
					{
						if (FullChunk.RemoveBlock(FOSRMSBlockCoord(X, Y, Z))) { ++FullRemoved; }
					}
				}
			}
			Check(FullRemoved == 32768 && FullChunk.GetRemovedCount() == 32768, TEXT("Hele chunk van 32.768 blokken verwijderd"));
			Check(FullChunk.GetEditMemoryBytes() < 4096, TEXT("Volledig verwijderde chunk neemt weinig geheugen"));

			FOSRMSVoxelWorld Cls(5000.0, 1);
			Check(Cls.ClassifyChunk(FOSRMSChunkCoord(0, 0, 0)) == EOSRMSChunkClass::Solid, TEXT("Chunk in het binnenste is Solid"));
			Check(Cls.ClassifyChunk(FOSRMSChunkCoord(200, 0, 0)) == EOSRMSChunkClass::Empty, TEXT("Chunk ver buiten is Empty"));
			Check(Cls.ClassifyChunk(FOSRMSChunkCoord(156, 0, 0)) == EOSRMSChunkClass::Mixed, TEXT("Chunk aan de rand is Mixed"));
			Cls.RemoveBlock(FOSRMSBlockCoord(10, 10, 10));
			Check(Cls.ClassifyChunk(FOSRMSChunkCoord(0, 0, 0)) == EOSRMSChunkClass::Mixed, TEXT("Chunk met een gat is Mixed"));

			UE_LOG(LogOSRMSVoxel, Log, TEXT("Test klaar: %d geslaagd, %d mislukt"), Passed, Failed);
		}));