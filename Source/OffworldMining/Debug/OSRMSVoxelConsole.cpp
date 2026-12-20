#include "OSRMSVoxelWorld.h"
#include "AsteroidDefinition.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "UObject/UObjectGlobals.h"

namespace
{
	// Builds the debug world from the starter asteroid Data Asset.
	// The asset path is read from Config/DefaultGame.ini, section [OffworldMining], key StarterAsteroidPath.
	// When the path is missing or the asset cannot be loaded, the earlier fixed values are used.
	FOSRMSVoxelWorld MakeDebugWorld()
	{
		double Radius = 5000.0;
		int32 Seed = 1;
		double Amplitude = 0.12;
		FOSRMSCraterSettings Craters;

		FString AssetPath;
		GConfig->GetString(TEXT("OffworldMining"), TEXT("StarterAsteroidPath"), AssetPath, GGameIni);

		if (AssetPath.IsEmpty())
		{
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("Debug world: no StarterAsteroidPath in DefaultGame.ini, using fixed values."));
		}
		else if (const UAsteroidDefinition* Definition = LoadObject<UAsteroidDefinition>(nullptr, *AssetPath))
		{
			Radius = Definition->RadiusMeters;
			Seed = Definition->Seed;
			Amplitude = Definition->ShapeAmplitude;
			Craters.Count = Definition->BroadCraterCount;
			Craters.MinRadius = Definition->BroadCraterRadiusRangeMeters.X;
			Craters.MaxRadius = Definition->BroadCraterRadiusRangeMeters.Y;
			Craters.MinDepth = Definition->BroadCraterDepthRangeMeters.X;
			Craters.MaxDepth = Definition->BroadCraterDepthRangeMeters.Y;
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Debug world from Data Asset %s: radius %.1f, seed %d, shape amplitude %.3f, craters %d"),
				*Definition->AsteroidName.ToString(), Radius, Seed, Amplitude, Craters.Count);
		}
		else
		{
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("Debug world: Data Asset '%s' could not be loaded, using fixed values."), *AssetPath);
		}

		return FOSRMSVoxelWorld(Radius, Seed, Amplitude, Craters);
	}
}

// This function must stay outside any namespace: other files link to it.
FOSRMSVoxelWorld& OSRMSGetDebugVoxelWorld()
{
	static FOSRMSVoxelWorld World = MakeDebugWorld();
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
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("Usage: command X Y Z (integers in meters)"));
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
	TEXT("Shows the state and composition of a block. Usage: OSRMS.Voxel.Get X Y Z"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			FOSRMSBlockCoord Coord;
			if (!ParseCoord(Args, Coord)) { return; }
			FOSRMSVoxelWorld& World = GetDebugWorld();
			const FOSRMSBlockComposition C = World.GetComposition(Coord);
			int32 Amounts[OSRMSVoxelConstants::ResourceCount];
			C.GetAmounts(Amounts);
			FString Text;
			for (int32 i = 0; i < OSRMSVoxelConstants::ResourceCount; ++i)
			{
				Text += FString::Printf(TEXT("%s %d%s"), OSRMSGetResourceName(i), Amounts[i],
					(i + 1 < OSRMSVoxelConstants::ResourceCount) ? TEXT(", ") : TEXT(""));
			}
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Block (%d,%d,%d): %s | %s"),
				Coord.X, Coord.Y, Coord.Z, StateToText(World.GetBlockState(Coord)), *Text);
		}));

static FAutoConsoleCommand GOSRMSVoxelRemove(
	TEXT("OSRMS.Voxel.Remove"),
	TEXT("Removes a block. Usage: OSRMS.Voxel.Remove X Y Z"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			FOSRMSBlockCoord Coord;
			if (!ParseCoord(Args, Coord)) { return; }
			const bool bRemoved = GetDebugWorld().RemoveBlock(Coord);
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Block (%d,%d,%d): %s"), Coord.X, Coord.Y, Coord.Z,
				bRemoved ? TEXT("removed") : TEXT("nothing removed (outside the asteroid or already removed)"));
		}));

static FAutoConsoleCommand GOSRMSVoxelStats(
	TEXT("OSRMS.Voxel.Stats"),
	TEXT("Shows the number of removed blocks and the memory used by the edits."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			FOSRMSVoxelWorld& World = GetDebugWorld();
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Removed blocks: %d, edited chunks: %d, edit memory: %llu bytes"),
				World.GetRemovedCount(), World.GetEditedChunkCount(), uint64(World.GetEditMemoryBytes()));
		}));

static FAutoConsoleCommand GOSRMSVoxelTest(
	TEXT("OSRMS.Voxel.Test"),
	TEXT("Runs the automatic checks."),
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
			Check(Test.GetBlockState(FOSRMSBlockCoord(0, 0, 0)) == EOSRMSBlockState::Solid, TEXT("Centre is Solid"));
			Check(Test.GetBlockState(FOSRMSBlockCoord(6000, 0, 0)) == EOSRMSBlockState::Outside, TEXT("6000 m is Outside"));
			Check(Test.GetBlockState(FOSRMSBlockCoord(4999, 0, 0)) == EOSRMSBlockState::Solid, TEXT("Block 4999 is Solid"));
			Check(Test.GetBlockState(FOSRMSBlockCoord(5000, 0, 0)) == EOSRMSBlockState::Outside, TEXT("Block 5000 is Outside"));
			Check(Test.GetComposition(FOSRMSBlockCoord(10, 10, 10)).Sum() == 100, TEXT("Composition adds up to 100"));
			Check(FOSRMSVoxelWorld::WorldMetersToBlock(FVector(0.2, -0.2, 1.7)) == FOSRMSBlockCoord(0, -1, 1), TEXT("Meters to block"));

			const FOSRMSBlockCoord Target(10, 10, 10);
			Check(Test.RemoveBlock(Target), TEXT("First removal succeeds"));
			Check(Test.GetBlockState(Target) == EOSRMSBlockState::Removed, TEXT("Block is Removed"));
			Check(!Test.RemoveBlock(Target), TEXT("Second removal fails"));
			Check(!Test.RemoveBlock(FOSRMSBlockCoord(6000, 0, 0)), TEXT("Removing outside the asteroid fails"));
			Check(Test.GetRemovedCount() == 1, TEXT("Removed count is 1"));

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
			Check(RemovedNow == 100000 && Bulk.GetRemovedCount() == 100000, TEXT("100,000 blocks removed"));
			UE_LOG(LogOSRMSVoxel, Log, TEXT("100,000 removals: %.3f s, memory: %llu bytes, edited chunks: %d"),
				Seconds, uint64(Bulk.GetEditMemoryBytes()), Bulk.GetEditedChunkCount());

			FOSRMSVoxelWorld Neg(5000.0, 1);
			Check(Neg.RemoveBlock(FOSRMSBlockCoord(-1, -1, -1)) && Neg.GetBlockState(FOSRMSBlockCoord(-1, -1, -1)) == EOSRMSBlockState::Removed, TEXT("Negative coordinates work"));
			Check(Neg.GetBlockState(FOSRMSBlockCoord(31, 31, 31)) == EOSRMSBlockState::Solid && Neg.GetBlockState(FOSRMSBlockCoord(-2, -1, -1)) == EOSRMSBlockState::Solid, TEXT("Neighbouring blocks stay Solid"));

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
			Check(FullRemoved == 32768 && FullChunk.GetRemovedCount() == 32768, TEXT("Entire chunk of 32,768 blocks removed"));
			Check(FullChunk.GetEditMemoryBytes() < 4096, TEXT("A fully removed chunk uses little memory"));

			FOSRMSVoxelWorld Cls(5000.0, 1);
			Check(Cls.ClassifyChunk(FOSRMSChunkCoord(0, 0, 0)) == EOSRMSChunkClass::Solid, TEXT("Chunk in the interior is Solid"));
			Check(Cls.ClassifyChunk(FOSRMSChunkCoord(200, 0, 0)) == EOSRMSChunkClass::Empty, TEXT("Chunk far outside is Empty"));
			Check(Cls.ClassifyChunk(FOSRMSChunkCoord(156, 0, 0)) == EOSRMSChunkClass::Mixed, TEXT("Chunk at the edge is Mixed"));
			Cls.RemoveBlock(FOSRMSBlockCoord(10, 10, 10));
			Check(Cls.ClassifyChunk(FOSRMSChunkCoord(0, 0, 0)) == EOSRMSChunkClass::Mixed, TEXT("Chunk with a hole is Mixed"));

			UE_LOG(LogOSRMSVoxel, Log, TEXT("Test finished: %d passed, %d failed"), Passed, Failed);
		}));