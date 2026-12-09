#include "OSRMSVoxelWorld.h"
#include "OSRMSVoxelDebugChunk.h"
#include "OSRMSVoxelStreamer.h"
#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Engine/World.h"
#include "EngineUtils.h"

namespace
{
	FString MakeSavePath(const FString& Name)
	{
		return FPaths::ConvertRelativePathToFull(
			FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("OSRMS"), Name + TEXT(".osrmsedits")));
	}

	bool IsValidName(const FString& Name)
	{
		if (Name.IsEmpty() || Name.Len() > 40)
		{
			return false;
		}
		for (TCHAR Ch : Name)
		{
			if (!FChar::IsAlnum(Ch) && Ch != TEXT('_'))
			{
				return false;
			}
		}
		return true;
	}

	FString NameFromArgs(const TArray<FString>& Args)
	{
		return Args.Num() > 0 ? Args[0] : FString(TEXT("start"));
	}

	void RefreshChunks(UWorld* World)
	{
		if (!World)
		{
			return;
		}
		for (TActorIterator<AOSRMSVoxelStreamer> It(World); It; ++It)
		{
			It->UnloadAll();
		}
		for (TActorIterator<AOSRMSVoxelDebugChunk> It(World); It; ++It)
		{
			It->Rebuild();
		}
	}
}

static FAutoConsoleCommand GOSRMSVoxelSave(
	TEXT("OSRMS.Voxel.Save"),
	TEXT("Bewaart de wijzigingen. Gebruik: OSRMS.Voxel.Save [naam, standaard start]"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			const FString Name = NameFromArgs(Args);
			if (!IsValidName(Name))
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Naam mag alleen letters, cijfers en _ bevatten (maximaal 40 tekens)."));
				return;
			}
			const FString Path = MakeSavePath(Name);
			FString Message;
			const bool bOk = OSRMSGetDebugVoxelWorld().SaveEdits(Path, Message);
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Opslaan %s: %s (%s)"), bOk ? TEXT("gelukt") : TEXT("mislukt"), *Message, *Path);
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelLoad(
	TEXT("OSRMS.Voxel.Load"),
	TEXT("Laadt bewaarde wijzigingen. Gebruik: OSRMS.Voxel.Load [naam, standaard start]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const FString Name = NameFromArgs(Args);
			if (!IsValidName(Name))
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Naam mag alleen letters, cijfers en _ bevatten (maximaal 40 tekens)."));
				return;
			}
			const FString Path = MakeSavePath(Name);
			FString Message;
			const bool bOk = OSRMSGetDebugVoxelWorld().LoadEdits(Path, Message);
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Laden %s: %s (%s)"), bOk ? TEXT("gelukt") : TEXT("mislukt"), *Message, *Path);
			if (bOk)
			{
				RefreshChunks(World);
			}
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSVoxelReset(
	TEXT("OSRMS.Voxel.Reset"),
	TEXT("Verwijdert alle wijzigingen uit het geheugen (het opgeslagen bestand blijft staan)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			OSRMSGetDebugVoxelWorld().ClearEdits();
			RefreshChunks(World);
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Alle wijzigingen uit het geheugen gewist."));
		}));

static FAutoConsoleCommand GOSRMSVoxelTestSave(
	TEXT("OSRMS.Voxel.TestSave"),
	TEXT("Voert de controles van opslaan en laden uit."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			int32 Passed = 0;
			int32 Failed = 0;
			auto Check = [&](bool bOk, const TCHAR* Name)
				{
					if (bOk) { ++Passed; UE_LOG(LogOSRMSVoxel, Log, TEXT("PASS: %s"), Name); }
					else { ++Failed; UE_LOG(LogOSRMSVoxel, Error, TEXT("FAIL: %s"), Name); }
				};

			const FString PathA = MakeSavePath(TEXT("_test"));
			const FString PathB = MakeSavePath(TEXT("_test_afgekapt"));
			FString Message;

			FOSRMSVoxelWorld A(5000.0, 1, 0.12);
			for (int32 X = -20; X < 20; ++X)
			{
				for (int32 Y = -20; Y < 20; ++Y)
				{
					for (int32 Z = 4960; Z < 5000; ++Z)
					{
						A.RemoveBlock(FOSRMSBlockCoord(X, Y, Z));
					}
				}
			}
			for (int32 X = 0; X < 32; ++X)
			{
				for (int32 Y = 0; Y < 32; ++Y)
				{
					for (int32 Z = 0; Z < 32; ++Z)
					{
						A.RemoveBlock(FOSRMSBlockCoord(X, Y, Z));
					}
				}
			}

			Check(A.SaveEdits(PathA, Message), TEXT("Opslaan lukt"));
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Opslaan: %s"), *Message);

			FOSRMSVoxelWorld B(5000.0, 1, 0.12);
			Check(B.LoadEdits(PathA, Message), TEXT("Laden lukt"));
			Check(B.GetRemovedCount() == A.GetRemovedCount(), TEXT("Aantal verwijderde blokken is gelijk"));
			Check(B.GetEditedChunkCount() == A.GetEditedChunkCount(), TEXT("Aantal bewerkte chunks is gelijk"));

			FRandomStream Rng(77);
			bool bAllEqual = true;
			for (int32 i = 0; i < 40000; ++i)
			{
				FOSRMSBlockCoord Coord;
				if ((i % 2) == 0)
				{
					Coord = FOSRMSBlockCoord(Rng.RandRange(-70, 70), Rng.RandRange(-70, 70), Rng.RandRange(4930, 5010));
				}
				else
				{
					Coord = FOSRMSBlockCoord(Rng.RandRange(-10, 40), Rng.RandRange(-10, 40), Rng.RandRange(-10, 40));
				}
				if (A.GetBlockState(Coord) != B.GetBlockState(Coord))
				{
					bAllEqual = false;
					break;
				}
			}
			Check(bAllEqual, TEXT("Alle gecontroleerde blokken zijn na laden gelijk"));

			TArray<uint8> Bytes;
			FFileHelper::LoadFileToArray(Bytes, *PathA);
			TArray<uint8> Half;
			Half.Append(Bytes.GetData(), Bytes.Num() / 2);
			FFileHelper::SaveArrayToFile(Half, *PathB);
			FOSRMSVoxelWorld C(5000.0, 1, 0.12);
			const bool bTruncatedLoaded = C.LoadEdits(PathB, Message);
			Check(!bTruncatedLoaded && C.GetRemovedCount() == 0, TEXT("Afgekapt bestand wordt geweigerd en de wereld blijft leeg"));

			FOSRMSVoxelWorld D(5000.0, 2, 0.12);
			Check(!D.LoadEdits(PathA, Message), TEXT("Bestand van een andere wereld wordt geweigerd"));

			B.ClearEdits();
			Check(B.GetRemovedCount() == 0 && B.GetEditedChunkCount() == 0, TEXT("Wissen werkt"));

			IFileManager::Get().Delete(*PathA);
			IFileManager::Get().Delete(*PathB);
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Test klaar: %d geslaagd, %d mislukt"), Passed, Failed);
		}));