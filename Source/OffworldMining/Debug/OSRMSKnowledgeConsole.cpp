#include "OSRMSKnowledge.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"

namespace
{
	// HIVE stands on top of the asteroid: the highest solid block on the +Z axis.
	FOSRMSBlockCoord DefaultHiveBlock(const FOSRMSVoxelWorld& World)
	{
		int32 Z = FMath::FloorToInt(World.GetSurfaceRadius(FVector(0.0, 0.0, 1.0))) + 1;
		for (int32 i = 0; i < 16 && World.GetBlockState(FOSRMSBlockCoord(0, 0, Z)) != EOSRMSBlockState::Solid; ++i)
		{
			--Z;
		}
		return FOSRMSBlockCoord(0, 0, Z);
	}
}

static FAutoConsoleCommand GOSRMSKnowScan(
	TEXT("OSRMS.Know.Scan"),
	TEXT("Scans around HIVE and marks solid blocks as known. Usage: OSRMS.Know.Scan [radius meters, 1 to 500, default 250] [X Y Z block of the centre, default top of the asteroid]"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (Args.Num() != 0 && Args.Num() != 1 && Args.Num() != 4)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Expected no arguments, a radius, or a radius plus X Y Z."));
				return;
			}
			const double Radius = FMath::Clamp(Args.Num() > 0 ? FCString::Atod(*Args[0]) : 250.0, 1.0, 500.0);
			const FOSRMSVoxelWorld& World = OSRMSGetDebugVoxelWorld();
			const FOSRMSBlockCoord Centre = Args.Num() == 4
				? FOSRMSBlockCoord(FCString::Atoi(*Args[1]), FCString::Atoi(*Args[2]), FCString::Atoi(*Args[3]))
				: DefaultHiveBlock(World);

			FOSRMSKnowledge& Know = OSRMSGetKnowledge();
			const double Start = FPlatformTime::Seconds();
			const int64 Added = Know.ScanSphere(World, Centre, Radius);
			const double Ms = (FPlatformTime::Seconds() - Start) * 1000.0;
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Scan: radius %.0f m around block (%d, %d, %d): %lld newly known, %lld known in total, %d chunks, %.1f MB, %.0f ms"),
				Radius, Centre.X, Centre.Y, Centre.Z, Added, Know.GetKnownCount(), Know.GetChunkCount(),
				double(Know.GetMemoryBytes()) / (1024.0 * 1024.0), Ms);
		}));

static FAutoConsoleCommand GOSRMSKnowStats(
	TEXT("OSRMS.Know.Stats"),
	TEXT("Shows the size of the knowledge layer and checks the count."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			const FOSRMSKnowledge& Know = OSRMSGetKnowledge();
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Knowledge: %lld known blocks (recount %lld), %d chunks, %.1f MB"),
				Know.GetKnownCount(), Know.RecountKnown(), Know.GetChunkCount(), double(Know.GetMemoryBytes()) / (1024.0 * 1024.0));
		}));

static FAutoConsoleCommand GOSRMSKnowClear(
	TEXT("OSRMS.Know.Clear"),
	TEXT("Forgets everything."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			OSRMSGetKnowledge().Clear();
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Knowledge cleared."));
		}));

static FAutoConsoleCommand GOSRMSKnowQuery(
	TEXT("OSRMS.Know.Query"),
	TEXT("Shows the data of a block, only if it is known. Usage: OSRMS.Know.Query X Y Z"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (Args.Num() < 3)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Expected 3 integers."));
				return;
			}
			const FOSRMSBlockCoord Coord(FCString::Atoi(*Args[0]), FCString::Atoi(*Args[1]), FCString::Atoi(*Args[2]));
			FOSRMSBlockComposition Comp;
			if (!OSRMSGetKnowledge().TryGetComposition(OSRMSGetDebugVoxelWorld(), Coord, Comp))
			{
				UE_LOG(LogOSRMSVoxel, Log, TEXT("Block (%d, %d, %d): unknown, no data."), Coord.X, Coord.Y, Coord.Z);
				return;
			}
			int32 Amounts[OSRMSVoxelConstants::ResourceCount];
			Comp.GetAmounts(Amounts);
			FString Text;
			for (int32 i = 0; i < OSRMSVoxelConstants::ResourceCount; ++i)
			{
				Text += FString::Printf(TEXT("%s %d%s"), OSRMSGetResourceName(i), Amounts[i], (i + 1 < OSRMSVoxelConstants::ResourceCount) ? TEXT(", ") : TEXT(""));
			}
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Block (%d, %d, %d): known | %s"), Coord.X, Coord.Y, Coord.Z, *Text);
		}));

static FAutoConsoleCommand GOSRMSKnowTest(
	TEXT("OSRMS.Know.Test"),
	TEXT("Runs the checks of the knowledge layer on its own world, without touching the real knowledge."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			int32 Passed = 0;
			int32 Failed = 0;
			auto Check = [&](bool bOk, const TCHAR* Name)
				{
					if (bOk) { ++Passed; UE_LOG(LogOSRMSVoxel, Log, TEXT("PASS: %s"), Name); }
					else { ++Failed; UE_LOG(LogOSRMSVoxel, Error, TEXT("FAIL: %s"), Name); }
				};

			FOSRMSVoxelWorld World(5000.0, 1);
			FOSRMSKnowledge Know;
			const FOSRMSBlockCoord Top = DefaultHiveBlock(World);
			const FOSRMSBlockCoord Near(Top.X, Top.Y, Top.Z - 10);
			const FOSRMSBlockCoord Far(Top.X, Top.Y, Top.Z - 30);
			const FOSRMSBlockCoord Above(Top.X, Top.Y, Top.Z + 10);
			FOSRMSBlockComposition Comp;

			Check(Know.GetKnownCount() == 0 && !Know.IsKnown(Near), TEXT("Nothing is known at the start"));
			const int64 First = Know.ScanSphere(World, Top, 20.0);
			Check(First > 15000 && First < 19000, TEXT("A scan of 20 m marks about a half sphere of solid blocks"));
			Check(World.GetBlockState(Near) == EOSRMSBlockState::Solid && Know.IsKnown(Near), TEXT("A solid block 10 m deep is known"));
			Check(!Know.IsKnown(Far), TEXT("A block 30 m deep is still unknown"));
			Check(!Know.IsKnown(Above), TEXT("Air above the surface is not known"));
			Check(Know.TryGetComposition(World, Near, Comp) && Comp.Sum() == 100, TEXT("A known block gives its composition (adds up to 100)"));
			Check(!Know.TryGetComposition(World, Far, Comp), TEXT("An unknown block gives no data"));
			Check(Know.ScanSphere(World, Top, 20.0) == 0, TEXT("A second identical scan adds nothing"));
			Check(Know.GetKnownCount() == Know.RecountKnown(), TEXT("The count matches a recount"));
			Know.ScanSphere(World, Top, 40.0);
			Check(Know.IsKnown(Far), TEXT("A larger scan also makes the 30 m block known"));
			Check(Know.GetKnownCount() == Know.RecountKnown(), TEXT("The count still matches after the second scan"));
			Know.Clear();

			{
				FOSRMSKnowledge SphereKnow;
				FOSRMSKnowledge ShellKnow;
				SphereKnow.ScanSphere(World, Top, 40.0);
				ShellKnow.ScanShell(World, Top, -1.0, 13.0);
				ShellKnow.ScanShell(World, Top, 13.0, 27.0);
				ShellKnow.ScanShell(World, Top, 27.0, 40.0);
				Check(SphereKnow.GetKnownCount() == ShellKnow.GetKnownCount() && ShellKnow.GetKnownCount() == ShellKnow.RecountKnown(),
					TEXT("Three successive shells give the same blocks as one sphere"));
			}

			Check(Know.GetKnownCount() == 0 && Know.GetChunkCount() == 0 && !Know.IsKnown(Near), TEXT("Clear forgets everything"));
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Test finished: %d passed, %d failed"), Passed, Failed);
		}));