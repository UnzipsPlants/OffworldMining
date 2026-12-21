#include "OSRMSDevRunner.h"
#include "OSRMSVoxelWorld.h"
#include "HAL/IConsoleManager.h"
#include "Engine/World.h"
#include "Misc/Parse.h"

#if !UE_BUILD_SHIPPING

namespace
{
	AOSRMSDevRunner* GetRunner(UWorld* World)
	{
		if (!World || !World->IsGameWorld())
		{
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("The developer commands only work while playing (PIE or Game)."));
			return nullptr;
		}
		if (!AOSRMSDevRunner::IsDevEnabled())
		{
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("Developer mode is off. Use OSRMS.Dev.Enabled 1, or start with -OSRMSDev."));
			return nullptr;
		}
		return AOSRMSDevRunner::FindOrCreate(World);
	}
}

static FAutoConsoleCommandWithWorldAndArgs GOSRMSDevSpawnDiggers(
	TEXT("OSRMS.Dev.SpawnDiggers"),
	TEXT("Spawns Diggers on a grid on the surface, in batches. Usage: OSRMS.Dev.SpawnDiggers Count [OriginX OriginY] [Spacing]. Default origin 30 0, spacing 3 m. The maximum is OSRMS.Digger.MaxCount."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AOSRMSDevRunner* Runner = GetRunner(World);
			if (!Runner) { return; }
			if (Args.Num() < 1)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Usage: OSRMS.Dev.SpawnDiggers Count [OriginX OriginY] [Spacing]"));
				return;
			}
			const int32 Count = FCString::Atoi(*Args[0]);
			FVector2D Origin(30.0, 0.0);
			double Spacing = 3.0;
			if (Args.Num() >= 3)
			{
				Origin = FVector2D(FCString::Atod(*Args[1]), FCString::Atod(*Args[2]));
			}
			if (Args.Num() >= 4)
			{
				Spacing = FCString::Atod(*Args[3]);
			}
			Runner->QueueDiggers(Count, Origin, Spacing);
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSDevDigBox(
	TEXT("OSRMS.Dev.DigBox"),
	TEXT("Adds a large box of blocks to the dig task list, in parts over several frames. Usage: OSRMS.Dev.DigBox MinX MinY MinZ SizeX SizeY SizeZ (maximum 5,000,000 blocks)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AOSRMSDevRunner* Runner = GetRunner(World);
			if (!Runner) { return; }
			if (Args.Num() < 6)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Expected 6 integers: MinX MinY MinZ SizeX SizeY SizeZ."));
				return;
			}
			Runner->QueueDigBox(
				FOSRMSBlockCoord(FCString::Atoi(*Args[0]), FCString::Atoi(*Args[1]), FCString::Atoi(*Args[2])),
				FIntVector(FCString::Atoi(*Args[3]), FCString::Atoi(*Args[4]), FCString::Atoi(*Args[5])));
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSDevCancel(
	TEXT("OSRMS.Dev.Cancel"),
	TEXT("Stops the running spawn and dig queues of the developer mode."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (AOSRMSDevRunner* Runner = GetRunner(World))
			{
				Runner->CancelQueues();
			}
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSDevStatus(
	TEXT("OSRMS.Dev.Status"),
	TEXT("Shows the state of the developer queues and the Diggers."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (AOSRMSDevRunner* Runner = GetRunner(World))
			{
				Runner->LogStatus();
			}
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSDevDigSurface(
	TEXT("OSRMS.Dev.DigSurface"),
	TEXT("Digs a band under the surface of a rectangle. Usage: OSRMS.Dev.DigSurface MinX MinY SizeX SizeY Layers (blocks from the centre; Layers = depth below the lowest surface point of the rectangle)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AOSRMSDevRunner* Runner = GetRunner(World);
			if (!Runner) { return; }
			if (Args.Num() < 5)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Expected 5 integers: MinX MinY SizeX SizeY Layers."));
				return;
			}
			Runner->QueueDigSurface(FCString::Atoi(*Args[0]), FCString::Atoi(*Args[1]), FCString::Atoi(*Args[2]), FCString::Atoi(*Args[3]), FCString::Atoi(*Args[4]));
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSDevReportStart(
	TEXT("OSRMS.Dev.Report.Start"),
	TEXT("Starts a CSV report in Saved/OSRMS/Tests. Usage: OSRMS.Dev.Report.Start Name [Seconds]. With Seconds the report stops by itself."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AOSRMSDevRunner* Runner = GetRunner(World);
			if (!Runner) { return; }
			const FString Name = Args.Num() >= 1 ? Args[0] : FString(TEXT("test"));
			const double Seconds = Args.Num() >= 2 ? FCString::Atod(*Args[1]) : 0.0;
			Runner->StartReport(Name, Seconds);
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSDevReportStop(
	TEXT("OSRMS.Dev.Report.Stop"),
	TEXT("Stops the running CSV report."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (AOSRMSDevRunner* Runner = GetRunner(World))
			{
				Runner->StopReport();
			}
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSDevNote(
	TEXT("OSRMS.Dev.Note"),
	TEXT("Saves a note in the report that describes the test. Usage: OSRMS.Dev.Note any text"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AOSRMSDevRunner* Runner = GetRunner(World);
			if (!Runner) { return; }
			FString Text;
			for (int32 i = 0; i < Args.Num(); ++i)
			{
				Text += (i > 0 ? TEXT(" ") : TEXT("")) + Args[i];
			}
			Runner->SetNote(Text);
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSDevHud(
	TEXT("OSRMS.Dev.Hud"),
	TEXT("Shows or hides the meter on the screen. Usage: OSRMS.Dev.Hud 1 or OSRMS.Dev.Hud 0"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AOSRMSDevRunner* Runner = GetRunner(World);
			if (!Runner) { return; }
			Runner->SetHud(Args.Num() < 1 || FCString::Atoi(*Args[0]) != 0);
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSDevScenario(
	TEXT("OSRMS.Dev.Scenario"),
	TEXT("Runs an automatic test. Usage: OSRMS.Dev.Scenario sealed|surface|bigarea|scale|idle|stop [Diggers=N] [Counts=A+B+C] [Seconds=S] [TimeScale=T] [Side=B]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AOSRMSDevRunner* Runner = GetRunner(World);
			if (!Runner) { return; }
			if (Args.Num() < 1)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Usage: OSRMS.Dev.Scenario sealed|surface|bigarea|scale|idle|stop [Diggers=N] [Counts=A+B+C] [Seconds=S] [TimeScale=T] [Side=B]"));
				return;
			}
			const FString Kind = Args[0].ToLower();
			if (Kind == TEXT("stop"))
			{
				Runner->StopScenarios();
				return;
			}

			FString Options;
			for (int32 i = 1; i < Args.Num(); ++i)
			{
				Options += Args[i] + TEXT(" ");
			}

			int32 ResetTerrainValue = 1;
			FParse::Value(*Options, TEXT("ResetTerrain="), ResetTerrainValue);

			TArray<AOSRMSDevRunner::FScenarioRun> Runs;
			if (Kind == TEXT("scale") || Kind == TEXT("idle"))
			{
				const bool bIdle = (Kind == TEXT("idle"));
				FString CountsText = bIdle ? FString(TEXT("1000+5000+10000")) : FString(TEXT("100+250+500+1000"));
				float SeriesTimeScale = bIdle ? 1.0f : 10.0f;
				float SeriesSeconds = 60.0f;
				int32 SeriesSide = 40;
				FParse::Value(*Options, TEXT("Counts="), CountsText);
				FParse::Value(*Options, TEXT("TimeScale="), SeriesTimeScale);
				FParse::Value(*Options, TEXT("Seconds="), SeriesSeconds);
				FParse::Value(*Options, TEXT("Side="), SeriesSide);
				int32 BaseOffsetX = 0;
				FParse::Value(*Options, TEXT("OffsetX="), BaseOffsetX);

				TArray<FString> Parts;
				CountsText.ParseIntoArray(Parts, TEXT("+"), true);
				for (const FString& Part : Parts)
				{
					AOSRMSDevRunner::FScenarioRun Run;
					Run.Diggers = FMath::Clamp(FCString::Atoi(*Part), 1, 100000);
					Run.bIdle = bIdle;
					Run.Side = FMath::Clamp(SeriesSide, 4, 400);
					Run.TimeScale = FMath::Max(SeriesTimeScale, 1.0f);
					Run.Seconds = FMath::Clamp(double(SeriesSeconds), 5.0, 3600.0);
					Run.Name = FString::Printf(TEXT("%s%d"), *Kind, Run.Diggers);
					Run.OffsetX = BaseOffsetX;
					Run.bResetTerrain = (ResetTerrainValue != 0);
					Runs.Add(Run);
				}
			}
			else if (Kind == TEXT("sealed") || Kind == TEXT("surface") || Kind == TEXT("bigarea"))
			{
				AOSRMSDevRunner::FScenarioRun Run;
				Run.bSealed = (Kind == TEXT("sealed"));
				Run.Diggers = 100;
				Run.Side = (Kind == TEXT("bigarea")) ? 100 : 40;
				Run.TimeScale = (Kind == TEXT("sealed")) ? 1.0f : 10.0f;
				float Seconds = (Kind == TEXT("sealed")) ? 30.0f : ((Kind == TEXT("bigarea")) ? 120.0f : 60.0f);
				FParse::Value(*Options, TEXT("Diggers="), Run.Diggers);
				FParse::Value(*Options, TEXT("Side="), Run.Side);
				FParse::Value(*Options, TEXT("TimeScale="), Run.TimeScale);
				FParse::Value(*Options, TEXT("Seconds="), Seconds);
				FParse::Value(*Options, TEXT("OffsetX="), Run.OffsetX);
				Run.bResetTerrain = (ResetTerrainValue != 0);
				Run.Diggers = FMath::Clamp(Run.Diggers, 1, 100000);
				Run.Side = FMath::Clamp(Run.Side, 4, 400);
				Run.TimeScale = FMath::Max(Run.TimeScale, 1.0f);
				Run.Seconds = FMath::Clamp(double(Seconds), 5.0, 3600.0);
				Run.Name = FString::Printf(TEXT("%s%d"), *Kind, Run.Diggers);
				Runs.Add(Run);
			}
			else
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Unknown scenario '%s'. Use sealed, surface, bigarea, scale, idle or stop."), *Kind);
				return;
			}
			Runner->StartScenarios(Runs);
		}));

#endif