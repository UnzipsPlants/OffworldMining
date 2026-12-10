#include "OSRMSVoxelWorld.h"
#include "HAL/IConsoleManager.h"

static FAutoConsoleCommand GOSRMSVoxelSample(
	TEXT("OSRMS.Voxel.Sample"),
	TEXT("Counts resources in an area (solid blocks only, 1% of a block = 1 E). Usage: OSRMS.Voxel.Sample MinX MinY MinZ SizeX SizeY SizeZ"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (Args.Num() < 6)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Expected 6 integers."));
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
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Area too large (maximum 1,000,000 blocks)."));
				return;
			}

			const FOSRMSVoxelWorld& World = OSRMSGetDebugVoxelWorld();
			int64 Blocks = 0;
			int64 Totals[OSRMSVoxelConstants::ResourceCount] = {};
			for (int32 X = Mx; X < Mx + Sx; ++X)
			{
				for (int32 Y = My; Y < My + Sy; ++Y)
				{
					for (int32 Z = Mz; Z < Mz + Sz; ++Z)
					{
						const FOSRMSBlockCoord Coord(X, Y, Z);
						if (World.GetBlockState(Coord) != EOSRMSBlockState::Solid) { continue; }
						int32 Amounts[OSRMSVoxelConstants::ResourceCount];
						World.GetComposition(Coord).GetAmounts(Amounts);
						++Blocks;
						for (int32 i = 0; i < OSRMSVoxelConstants::ResourceCount; ++i)
						{
							Totals[i] += Amounts[i];
						}
					}
				}
			}

			int64 Sum = 0;
			FString Text;
			for (int32 i = 0; i < OSRMSVoxelConstants::ResourceCount; ++i)
			{
				Sum += Totals[i];
				Text += FString::Printf(TEXT("%s %lld E%s"), OSRMSGetResourceName(i), Totals[i],
					(i + 1 < OSRMSVoxelConstants::ResourceCount) ? TEXT(", ") : TEXT(""));
			}
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Area: %lld solid blocks | %s | total %lld E (expected %lld)"), Blocks, *Text, Sum, Blocks * 100);
		}));

static FAutoConsoleCommand GOSRMSVoxelTestComposition(
	TEXT("OSRMS.Voxel.TestComposition"),
	TEXT("Runs the composition and vein checks."),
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
			const FOSRMSBlockComposition Background;

			bool bAllSum100 = true;
			bool bDeterministic = true;
			bool bSeedDiffers = false;
			int32 Iron = 0, Carbon = 0, Copper = 0, Nickel = 0, Titanium = 0, Hydrated = 0, Total = 0, InVein = 0;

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
						if (A.Rock != A2.Rock || A.SilicateRock != A2.SilicateRock || A.IronOre != A2.IronOre || A.Carbon != A2.Carbon
							|| A.CopperOre != A2.CopperOre || A.NickelMaterial != A2.NickelMaterial || A.TitaniumMinerals != A2.TitaniumMinerals
							|| A.HydratedMinerals != A2.HydratedMinerals || A.Uranium != A2.Uranium) {
							bDeterministic = false;
						}
						if (A.Rock != B.Rock || A.IronOre != B.IronOre || A.Carbon != B.Carbon || A.CopperOre != B.CopperOre
							|| A.NickelMaterial != B.NickelMaterial || A.HydratedMinerals != B.HydratedMinerals) {
							bSeedDiffers = true;
						}
						if (A.IronOre > Background.IronOre) { ++Iron; }
						if (A.Carbon > Background.Carbon) { ++Carbon; }
						if (A.CopperOre > Background.CopperOre) { ++Copper; }
						if (A.NickelMaterial > Background.NickelMaterial) { ++Nickel; }
						if (A.TitaniumMinerals > Background.TitaniumMinerals) { ++Titanium; }
						if (A.HydratedMinerals > Background.HydratedMinerals) { ++Hydrated; }
						if (A.Rock != Background.Rock) { ++InVein; }
					}
				}
			}

			Check(bAllSum100, TEXT("Composition adds up to 100 everywhere"));
			Check(Iron > 0, TEXT("Iron veins occur"));
			Check(Carbon > 0, TEXT("Carbon veins occur"));
			Check(Copper > 0, TEXT("Copper veins occur"));
			Check(Nickel > 0, TEXT("Nickel veins occur"));
			Check(Titanium > 0, TEXT("Titanium veins occur"));
			Check(Hydrated > 0, TEXT("Hydrated mineral veins occur"));
			Check(bDeterministic, TEXT("The same location gives the same composition"));
			Check(bSeedDiffers, TEXT("A different seed gives a different world"));
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Vein share in the sample: %.2f%% of %d locations"), Total > 0 ? 100.0 * double(InVein) / double(Total) : 0.0, Total);
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Test finished: %d passed, %d failed"), Passed, Failed);
		}));