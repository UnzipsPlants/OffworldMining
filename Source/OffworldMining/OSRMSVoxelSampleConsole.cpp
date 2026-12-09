#include "OSRMSVoxelWorld.h"
#include "HAL/IConsoleManager.h"

static FAutoConsoleCommand GOSRMSVoxelSample(
	TEXT("OSRMS.Voxel.Sample"),
	TEXT("Telt grondstoffen in een gebied (alleen Solid, 1% van een blok = 1 E). Gebruik: OSRMS.Voxel.Sample MinX MinY MinZ GrootteX GrootteY GrootteZ"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (Args.Num() < 6)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Verwacht 6 hele getallen."));
				return;
			}
			const int32 Mx = FCString::Atoi(*Args[0]);
			const int32 My = FCString::Atoi(*Args[1]);
			const int32 Mz = FCString::Atoi(*Args[2]);
			const int32 Sx = FCString::Atoi(*Args[3]);
			const int32 Sy = FCString::Atoi(*Args[4]);
			const int32 Sz = FCString::Atoi(*Args[5]);
			if (Sx <= 0 || Sy <= 0 || Sz <= 0 || (int64(Sx) * Sy * Sz) > 1000000)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Gebied te groot (maximaal 1.000.000 blokken)."));
				return;
			}

			const FOSRMSVoxelWorld& World = OSRMSGetDebugVoxelWorld();
			int64 Blocks = 0, Rock = 0, Iron = 0, Carbon = 0, Copper = 0, Uranium = 0;
			for (int32 X = Mx; X < Mx + Sx; ++X)
			{
				for (int32 Y = My; Y < My + Sy; ++Y)
				{
					for (int32 Z = Mz; Z < Mz + Sz; ++Z)
					{
						const FOSRMSBlockCoord Coord(X, Y, Z);
						if (World.GetBlockState(Coord) != EOSRMSBlockState::Solid) { continue; }
						const FOSRMSBlockComposition C = World.GetComposition(Coord);
						++Blocks;
						Rock += C.Rock; Iron += C.IronOre; Carbon += C.Carbon; Copper += C.CopperOre; Uranium += C.Uranium;
					}
				}
			}
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Gebied: %lld vaste blokken | Rock %lld E, IronOre %lld E, Carbon %lld E, CopperOre %lld E, Uranium %lld E | totaal %lld E (verwacht %lld)"),
				Blocks, Rock, Iron, Carbon, Copper, Uranium, Rock + Iron + Carbon + Copper + Uranium, Blocks * 100);
		}));

static FAutoConsoleCommand GOSRMSVoxelTestComposition(
	TEXT("OSRMS.Voxel.TestComposition"),
	TEXT("Voert de controles van de samenstelling en aders uit."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			int32 Passed = 0;
			int32 Failed = 0;
			auto Check = [&](bool bOk, const TCHAR* Name)
				{
					if (bOk) { ++Passed; UE_LOG(LogOSRMSVoxel, Log, TEXT("PASS: %s"), Name); }
					else { ++Failed; UE_LOG(LogOSRMSVoxel, Error, TEXT("FAIL: %s"), Name); }
				};

			FOSRMSVoxelWorld WorldA(5000.0, 1);
			FOSRMSVoxelWorld WorldB(5000.0, 2);

			bool bAllSum100 = true;
			bool bDeterministic = true;
			bool bSeedDiffers = false;
			int32 Iron = 0, Carbon = 0, Copper = 0, Total = 0, InVein = 0;

			for (int32 X = -300; X < 300; X += 10)
			{
				for (int32 Y = -300; Y < 300; Y += 10)
				{
					for (int32 Z = -300; Z < 300; Z += 10)
					{
						const FOSRMSBlockCoord Coord(X, Y, Z);
						const FOSRMSBlockComposition A = WorldA.GetComposition(Coord);
						const FOSRMSBlockComposition A2 = WorldA.GetComposition(Coord);
						const FOSRMSBlockComposition B = WorldB.GetComposition(Coord);

						++Total;
						if (A.Sum() != 100) { bAllSum100 = false; }
						if (A.Rock != A2.Rock || A.IronOre != A2.IronOre || A.Carbon != A2.Carbon || A.CopperOre != A2.CopperOre || A.Uranium != A2.Uranium) { bDeterministic = false; }
						if (A.Rock != B.Rock || A.IronOre != B.IronOre || A.Carbon != B.Carbon || A.CopperOre != B.CopperOre) { bSeedDiffers = true; }
						if (A.IronOre > 5) { ++Iron; }
						if (A.Carbon > 3) { ++Carbon; }
						if (A.CopperOre > 2) { ++Copper; }
						if (A.Rock != 90) { ++InVein; }
					}
				}
			}

			Check(bAllSum100, TEXT("Samenstelling telt overal op tot 100"));
			Check(Iron > 0, TEXT("IJzeraders komen voor"));
			Check(Carbon > 0, TEXT("Koolstofaders komen voor"));
			Check(Copper > 0, TEXT("Koperaders komen voor"));
			Check(bDeterministic, TEXT("Dezelfde plek geeft dezelfde samenstelling"));
			Check(bSeedDiffers, TEXT("Een andere seed geeft een andere wereld"));
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Aderaandeel in de steekproef: %.2f%% van %d plekken"), Total > 0 ? 100.0 * double(InVein) / double(Total) : 0.0, Total);
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Test klaar: %d geslaagd, %d mislukt"), Passed, Failed);
		}));