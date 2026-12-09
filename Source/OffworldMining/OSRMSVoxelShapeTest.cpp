#include "OSRMSVoxelWorld.h"
#include "HAL/IConsoleManager.h"

static FAutoConsoleCommand GOSRMSVoxelTestShape(
	TEXT("OSRMS.Voxel.TestShape"),
	TEXT("Voert de controles van de asteroidevorm uit."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			int32 Passed = 0;
			int32 Failed = 0;
			auto Check = [&](bool bOk, const TCHAR* Name)
				{
					if (bOk) { ++Passed; UE_LOG(LogOSRMSVoxel, Log, TEXT("PASS: %s"), Name); }
					else { ++Failed; UE_LOG(LogOSRMSVoxel, Error, TEXT("FAIL: %s"), Name); }
				};

			FOSRMSVoxelWorld Shaped(5000.0, 1, 0.12);
			Check(FMath::Abs(Shaped.GetSurfaceRadius(FVector(0.0, 0.0, 1.0)) - 5000.0) < 0.01, TEXT("Bovenkant ligt op 5000 m"));
			Check(Shaped.GetBlockState(FOSRMSBlockCoord(0, 0, 4999)) == EOSRMSBlockState::Solid, TEXT("Blok 4999 boven is Solid"));
			Check(Shaped.GetBlockState(FOSRMSBlockCoord(0, 0, 5000)) == EOSRMSBlockState::Outside, TEXT("Blok 5000 boven is Outside"));
			Check(Shaped.GetMaxSurfaceRadius() - Shaped.GetMinSurfaceRadius() > 500.0, TEXT("De asteroide is niet rond"));
			Check(Shaped.GetMinSurfaceRadius() > 3000.0, TEXT("De kleinste straal blijft redelijk"));

			FRandomStream Rng(1234);
			int32 Checked = 0;
			int32 Bad = 0;
			int32 EmptyCount = 0;
			int32 SolidCount = 0;
			for (int32 i = 0; i < 300; ++i)
			{
				const FVector Dir = Rng.VRand();
				const double Radius = Rng.FRandRange(0.8, 1.25) * 5000.0;
				const FOSRMSChunkCoord Chunk = FOSRMSChunkCoord::FromBlock(FOSRMSVoxelWorld::WorldMetersToBlock(Dir * Radius));
				const EOSRMSChunkClass Class = Shaped.ClassifyChunk(Chunk);
				if (Class == EOSRMSChunkClass::Mixed) { continue; }

				const FOSRMSBlockCoord Min = Chunk.MinBlock();
				int32 SolidBlocks = 0;
				for (int32 X = 0; X < OSRMSVoxelConstants::ChunkSize; ++X)
				{
					for (int32 Y = 0; Y < OSRMSVoxelConstants::ChunkSize; ++Y)
					{
						for (int32 Z = 0; Z < OSRMSVoxelConstants::ChunkSize; ++Z)
						{
							if (Shaped.GetBlockState(FOSRMSBlockCoord(Min.X + X, Min.Y + Y, Min.Z + Z)) == EOSRMSBlockState::Solid)
							{
								++SolidBlocks;
							}
						}
					}
				}
				++Checked;
				if (Class == EOSRMSChunkClass::Empty) { ++EmptyCount; if (SolidBlocks > 0) { ++Bad; } }
				else { ++SolidCount; if (SolidBlocks != OSRMSVoxelConstants::BlocksPerChunk) { ++Bad; } }
			}
			Check(Checked > 50, TEXT("Voldoende chunks gecontroleerd"));
			Check(Bad == 0, TEXT("Chunkindeling klopt met de blokken"));
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Gecontroleerd: %d chunks (%d leeg, %d massief), straal %.0f tot %.0f m"),
				Checked, EmptyCount, SolidCount, Shaped.GetMinSurfaceRadius(), Shaped.GetMaxSurfaceRadius());
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Test klaar: %d geslaagd, %d mislukt"), Passed, Failed);
		}));