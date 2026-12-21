#include "OSRMSDevRunner.h"
#include "OSRMSVoxelDebugChunk.h"
#include "OSRMSDevStats.h"
#include "OSRMSDigManager.h"
#include "OSRMSDigger.h"
#include "OSRMSKnowledge.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

namespace
{
	TAutoConsoleVariable<int32> CVarDevEnabled(
		TEXT("OSRMS.Dev.Enabled"), 0,
		TEXT("1 = developer mode on. It can also be switched on with the command line option -OSRMSDev."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarSpawnPerFrame(
		TEXT("OSRMS.Dev.SpawnPerFrame"), 100,
		TEXT("Maximum number of Diggers spawned per frame by OSRMS.Dev.SpawnDiggers."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarQueueBudgetMs(
		TEXT("OSRMS.Dev.QueueBudgetMs"), 4.0f,
		TEXT("Time per frame in milliseconds for the developer queues (spawning and adding dig areas)."),
		ECVF_Default);

	constexpr int64 MaxDigBoxBlocks = 5000000;
	constexpr int32 MaxBlocksPerSubBox = 20000;
	constexpr uint64 HudKey = 0x4F53524D;

	FString CleanCsv(FString Text)
	{
		Text.ReplaceInline(TEXT(","), TEXT(" "));
		Text.ReplaceInline(TEXT("\r"), TEXT(" "));
		Text.ReplaceInline(TEXT("\n"), TEXT(" "));
		return Text;
	}

	void AppendToFile(const FString& Path, const FString& Text)
	{
		FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append);
	}
}

AOSRMSDevRunner::AOSRMSDevRunner()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

bool AOSRMSDevRunner::IsDevEnabled()
{
	static const bool bCommandLine = FParse::Param(FCommandLine::Get(), TEXT("OSRMSDev"));
	return bCommandLine || CVarDevEnabled.GetValueOnGameThread() > 0;
}

AOSRMSDevRunner* AOSRMSDevRunner::FindOrCreate(UWorld* World)
{
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<AOSRMSDevRunner> It(World); It; ++It)
	{
		return *It;
	}
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	return World->SpawnActor<AOSRMSDevRunner>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
}

void AOSRMSDevRunner::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (bReporting)
	{
		StopReport();
	}
	ScenarioPhase = EScenarioPhase::None;
	SetHud(false);
	Super::EndPlay(EndPlayReason);
}

AOSRMSDigManager* AOSRMSDevRunner::FindManager()
{
	if (Manager.IsValid())
	{
		return Manager.Get();
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<AOSRMSDigManager> It(World); It; ++It)
	{
		Manager = *It;
		return *It;
	}
	return nullptr;
}

AOSRMSDigManager* AOSRMSDevRunner::GetOrCreateManager()
{
	if (AOSRMSDigManager* Existing = FindManager())
	{
		return Existing;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	Manager = World->SpawnActor<AOSRMSDigManager>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	return Manager.Get();
}

void AOSRMSDevRunner::QueueDiggers(int32 Count, const FVector2D& OriginMeters, double SpacingMeters)
{
	if (SpawnRemaining > 0)
	{
		UE_LOG(LogOSRMSVoxel, Warning, TEXT("A spawn is still running (%d Diggers left). Wait for it or use OSRMS.Dev.Cancel."), SpawnRemaining);
		return;
	}

	int32 Existing = 0;
	for (TActorIterator<AOSRMSDigger> It(GetWorld()); It; ++It)
	{
		++Existing;
	}
	const int32 Allowed = FMath::Max(0, AOSRMSDigManager::GetMaxDiggers() - Existing);
	if (Count > Allowed)
	{
		UE_LOG(LogOSRMSVoxel, Warning, TEXT("Only %d more Diggers allowed (maximum %d, %d present). Raise OSRMS.Digger.MaxCount for more."),
			Allowed, AOSRMSDigManager::GetMaxDiggers(), Existing);
		Count = Allowed;
	}
	if (Count <= 0)
	{
		return;
	}

	SpawnTotal = Count;
	SpawnRemaining = Count;
	SpawnIndex = 0;
	SpawnColumns = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(float(Count))));
	SpawnOrigin = OriginMeters;
	SpawnSpacing = FMath::Max(SpacingMeters, 3.0);

	const int32 Rows = (Count + SpawnColumns - 1) / SpawnColumns;
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Queued %d Diggers on a grid of %d rows x %d columns, spacing %.1f m: X %.0f to %.0f, Y %.0f to %.0f (meters from the centre)."),
		Count, Rows, SpawnColumns, SpawnSpacing,
		SpawnOrigin.X, SpawnOrigin.X + double(Rows - 1) * SpawnSpacing,
		SpawnOrigin.Y, SpawnOrigin.Y + double(SpawnColumns - 1) * SpawnSpacing);
}

void AOSRMSDevRunner::QueueDigBox(const FOSRMSBlockCoord& Min, const FIntVector& Size)
{
	if (Size.X <= 0 || Size.Y <= 0 || Size.Z <= 0)
	{
		UE_LOG(LogOSRMSVoxel, Warning, TEXT("The size of the box must be positive."));
		return;
	}
	const int64 Total = int64(Size.X) * int64(Size.Y) * int64(Size.Z);
	if (Total > MaxDigBoxBlocks)
	{
		UE_LOG(LogOSRMSVoxel, Warning, TEXT("Box too large (%lld blocks, maximum %lld)."), Total, MaxDigBoxBlocks);
		return;
	}
	if (DigCursor < DigQueue.Num())
	{
		UE_LOG(LogOSRMSVoxel, Warning, TEXT("A dig area is still being added (%d of %d parts). Wait for it or use OSRMS.Dev.Cancel."), DigCursor, DigQueue.Num());
		return;
	}

	DigQueue.Reset();
	DigCursor = 0;
	DigAddedTotal = 0;
	DigSkippedTotal = 0;

	const int32 StepX = FMath::Min(Size.X, 32);
	const int32 StepY = FMath::Min(Size.Y, 32);
	const int32 StepZ = FMath::Max(1, FMath::Min(Size.Z, MaxBlocksPerSubBox / (StepX * StepY)));
	for (int32 X = 0; X < Size.X; X += StepX)
	{
		for (int32 Y = 0; Y < Size.Y; Y += StepY)
		{
			for (int32 Z = 0; Z < Size.Z; Z += StepZ)
			{
				FDigSubBox Sub;
				Sub.Min = FOSRMSBlockCoord(Min.X + X, Min.Y + Y, Min.Z + Z);
				Sub.Size = FIntVector(FMath::Min(StepX, Size.X - X), FMath::Min(StepY, Size.Y - Y), FMath::Min(StepZ, Size.Z - Z));
				DigQueue.Add(Sub);
			}
		}
	}
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Queued a dig area of %lld blocks in %d parts."), Total, DigQueue.Num());
}

void AOSRMSDevRunner::CancelQueues()
{
	SpawnRemaining = 0;
	DigQueue.Reset();
	DigCursor = 0;
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Developer queues cancelled. Diggers and tasks already created remain (OSRMS.Digger.Clear removes them)."));
}

void AOSRMSDevRunner::LogStatus() const
{
	int32 Diggers = 0;
	for (TActorIterator<AOSRMSDigger> It(GetWorld()); It; ++It)
	{
		++Diggers;
	}
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Dev: %d Diggers (maximum %d) | spawn queue: %d of %d left | dig queue: %d of %d parts done | added %lld blocks, %lld protected skipped"),
		Diggers, AOSRMSDigManager::GetMaxDiggers(), SpawnRemaining, SpawnTotal, DigCursor, DigQueue.Num(), DigAddedTotal, DigSkippedTotal);
}

void AOSRMSDevRunner::ProcessSpawns(double StartSeconds, double BudgetSeconds)
{
	AOSRMSDigManager* Mgr = GetOrCreateManager();
	UWorld* World = GetWorld();
	if (!Mgr || !World)
	{
		SpawnRemaining = 0;
		return;
	}

	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	const int32 PerFrame = FMath::Max(1, CVarSpawnPerFrame.GetValueOnGameThread());
	int32 SpawnedNow = 0;
	while (SpawnRemaining > 0 && SpawnedNow < PerFrame && (FPlatformTime::Seconds() - StartSeconds) < BudgetSeconds)
	{
		const int32 Row = SpawnIndex / SpawnColumns;
		const int32 Col = SpawnIndex % SpawnColumns;
		const double X = SpawnOrigin.X + double(Row) * SpawnSpacing;
		const double Y = SpawnOrigin.Y + double(Col) * SpawnSpacing;
		const FVector Direction(X, Y, Voxel.GetBaseRadius());
		const FVector Position = Direction.GetSafeNormal() * (Voxel.GetSurfaceRadius(Direction) + 0.5);

		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		AOSRMSDigger* Digger = World->SpawnActor<AOSRMSDigger>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (!Digger)
		{
			UE_LOG(LogOSRMSVoxel, Warning, TEXT("A Digger could not be created; the spawn is stopped."));
			SpawnRemaining = 0;
			return;
		}
		Digger->Init(Mgr, Position);
		++SpawnIndex;
		--SpawnRemaining;
		++SpawnedNow;
	}
	if (SpawnRemaining == 0)
	{
		UE_LOG(LogOSRMSVoxel, Log, TEXT("Spawned %d Diggers."), SpawnTotal);
	}
}

void AOSRMSDevRunner::ProcessDigQueue(double StartSeconds, double BudgetSeconds)
{
	AOSRMSDigManager* Mgr = GetOrCreateManager();
	if (!Mgr)
	{
		DigQueue.Reset();
		DigCursor = 0;
		return;
	}

	// At least one part per frame, so the queue always makes progress.
	do
	{
		const FDigSubBox& Sub = DigQueue[DigCursor];
		++DigCursor;
		int32 Skipped = 0;
		DigAddedTotal += Mgr->AddVolume(Sub.Min, Sub.Size, &Skipped);
		DigSkippedTotal += Skipped;
	} while (DigCursor < DigQueue.Num() && (FPlatformTime::Seconds() - StartSeconds) < BudgetSeconds);

	if (DigCursor >= DigQueue.Num())
	{
		UE_LOG(LogOSRMSVoxel, Log, TEXT("Dig area added: %lld solid blocks in the task list (%lld protected blocks skipped)."), DigAddedTotal, DigSkippedTotal);
		DigQueue.Reset();
		DigCursor = 0;
	}
}

void AOSRMSDevRunner::ResetInterval(double NowSeconds)
{
	OSRMSGetDevCounters() = FOSRMSDevCounters();
	PrevDiggerSeconds = 0.0;
	PrevRequestSeconds = 0.0;
	PrevManagerSeconds = 0.0;
	IntervalFrames = 0;
	IntervalDtSum = 0.0;
	IntervalDtMax = 0.0;
	IntervalSlow33 = 0;
	IntervalSlow50 = 0;
	LastSampleSeconds = NowSeconds;
	NextSampleSeconds = NowSeconds + 1.0;
}

void AOSRMSDevRunner::SetHud(bool bInHud)
{
	if (bInHud && !bHud)
	{
		ResetInterval(FPlatformTime::Seconds());
	}
	bHud = bInHud;
	if (!bHud && GEngine)
	{
		GEngine->RemoveOnScreenDebugMessage(HudKey);
	}
}

void AOSRMSDevRunner::SetNote(const FString& InNote)
{
	Note = InNote;
	if (bReporting)
	{
		AppendToFile(ReportPath, FString::Printf(TEXT("# note,%s\n"), *CleanCsv(Note)));
	}
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Note saved: %s"), *Note);
}

void AOSRMSDevRunner::StartReport(const FString& ScenarioName, double DurationSeconds)
{
	if (bReporting)
	{
		StopReport();
	}
	UWorld* World = GetWorld();

	ReportName = ScenarioName.IsEmpty() ? FString(TEXT("test")) : CleanCsv(ScenarioName).Replace(TEXT(" "), TEXT("_"));
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("OSRMS"), TEXT("Tests")));
	IFileManager::Get().MakeDirectory(*Directory, true);
	ReportPath = FPaths::Combine(Directory, FString::Printf(TEXT("OSRMS_%s_%s.csv"), *ReportName, *FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S"))));

#if UE_BUILD_DEBUG
	const TCHAR* Configuration = TEXT("Debug");
#elif UE_BUILD_DEVELOPMENT
	const TCHAR* Configuration = TEXT("Development");
#elif UE_BUILD_TEST
	const TCHAR* Configuration = TEXT("Test");
#else
	const TCHAR* Configuration = TEXT("Shipping");
#endif

	AOSRMSDigManager* Mgr = FindManager();
	FString Header;
	Header += TEXT("# OSRMS test report\n");
	Header += FString::Printf(TEXT("# started,%s\n"), *FDateTime::Now().ToString());
	Header += FString::Printf(TEXT("# scenario,%s\n"), *ReportName);
	Header += FString::Printf(TEXT("# note,%s\n"), *CleanCsv(Note));
	Header += FString::Printf(TEXT("# duration_seconds,%.0f\n"), DurationSeconds);
	Header += FString::Printf(TEXT("# engine,%s\n"), *FEngineVersion::Current().ToString());
	Header += FString::Printf(TEXT("# configuration,%s\n"), Configuration);
	Header += FString::Printf(TEXT("# mode,%s\n"), (World && World->WorldType == EWorldType::PIE) ? TEXT("PIE (editor)") : TEXT("Game"));
	Header += FString::Printf(TEXT("# cpu,%s\n"), *CleanCsv(FPlatformMisc::GetCPUBrand()));
	Header += FString::Printf(TEXT("# cores_physical,%d\n"), FPlatformMisc::NumberOfCores());
	Header += FString::Printf(TEXT("# cores_logical,%d\n"), FPlatformMisc::NumberOfCoresIncludingHyperthreads());
	Header += FString::Printf(TEXT("# gpu,%s\n"), *CleanCsv(FPlatformMisc::GetPrimaryGPUBrand()));
	Header += FString::Printf(TEXT("# ram_mb,%llu\n"), FPlatformMemory::GetConstants().TotalPhysical / (1024ull * 1024ull));
	Header += FString::Printf(TEXT("# terrain_seed,%d\n"), OSRMSGetDebugVoxelWorld().GetSeed());
	Header += FString::Printf(TEXT("# max_diggers_setting,%d\n"), AOSRMSDigManager::GetMaxDiggers());
	Header += FString::Printf(TEXT("# time_scale_at_start,%.0f\n"), Mgr ? Mgr->GetTimeScale() : 1.0f);
	Header += FString::Printf(TEXT("# isolation,%s\n"), *OSRMSDevDescribeIsolation());
	if (IConsoleVariable* MaxFpsVar = IConsoleManager::Get().FindConsoleVariable(TEXT("t.MaxFPS")))
	{
		Header += FString::Printf(TEXT("# cvar_t.MaxFPS,%s\n"), *MaxFpsVar->GetString());
	}
	if (IConsoleVariable* VSyncVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync")))
	{
		Header += FString::Printf(TEXT("# cvar_r.VSync,%s\n"), *VSyncVar->GetString());
	}
	if (IConsoleVariable* GcVar = IConsoleManager::Get().FindConsoleVariable(TEXT("gc.TimeBetweenPurgingPendingKillObjects")))
	{
		Header += FString::Printf(TEXT("# cvar_gc.TimeBetweenPurgingPendingKillObjects,%s\n"), *GcVar->GetString());
	}
	Header += FString::Printf(TEXT("# engine_max_tick_rate,%.0f\n"), GEngine ? GEngine->GetMaxTickRate(0.01f) : 0.0f);
	Header += TEXT("time_s,fps,frame_ms_avg,frame_ms_max,frames_over_33ms,frames_over_50ms,diggers,idle,walking,digging,to_hive,pending,claimed,available,dug_total,blocks_dug_per_s,delivered_E_per_s,digger_tick_ms_per_frame,request_target_ms_per_frame,request_target_calls_per_frame,request_target_failed_per_frame,manager_tick_ms_per_frame,chunk_rebuilds_per_s,actors,time_scale,removed_blocks,edit_memory_mb,known_blocks,known_memory_mb,process_memory_mb\n");
	FFileHelper::SaveStringToFile(Header, *ReportPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);

	const double Now = FPlatformTime::Seconds();
	ReportStartSeconds = Now;
	ReportDuration = FMath::Max(0.0, DurationSeconds);
	TotalFrames = 0;
	TotalDtSum = 0.0;
	TotalDtMax = 0.0;
	TotalSlow33 = 0;
	TotalSlow50 = 0;
	ResetInterval(Now);
	bReporting = true;
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Report started: %s"), *ReportPath);
}

void AOSRMSDevRunner::StopReport()
{
	if (!bReporting)
	{
		UE_LOG(LogOSRMSVoxel, Warning, TEXT("No report is running."));
		return;
	}
	bReporting = false;
	const double Seconds = FMath::Max(TotalDtSum, 0.0001);
	AppendToFile(ReportPath, FString::Printf(
		TEXT("# summary,frames,%lld,seconds,%.1f,avg_fps,%.1f,avg_frame_ms,%.2f,worst_frame_ms,%.1f,frames_over_33ms,%lld,frames_over_50ms,%lld\n"),
		TotalFrames, Seconds, double(TotalFrames) / Seconds, Seconds / FMath::Max<double>(double(TotalFrames), 1.0) * 1000.0,
		TotalDtMax * 1000.0, TotalSlow33, TotalSlow50));
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Report stopped: %s"), *ReportPath);
}

void AOSRMSDevRunner::TakeSample(double NowSeconds)
{
	ApplyIsolation();
	UWorld* World = GetWorld();
	FOSRMSDevCounters& Counters = OSRMSGetDevCounters();
	const double Elapsed = FMath::Max(NowSeconds - LastSampleSeconds, 0.0001);
	const double Frames = double(FMath::Max(IntervalFrames, 1));

	FDevSample S;
	S.TimeSeconds = bReporting ? (NowSeconds - ReportStartSeconds) : 0.0;
	S.Fps = double(IntervalFrames) / Elapsed;
	S.FrameMsAvg = IntervalDtSum / Frames * 1000.0;
	S.FrameMsMax = IntervalDtMax * 1000.0;
	S.Slow33 = IntervalSlow33;
	S.Slow50 = IntervalSlow50;

	if (World)
	{
		for (TActorIterator<AOSRMSDigger> It(World); It; ++It)
		{
			++S.Diggers;
			switch (It->GetState())
			{
			case EOSRMSDiggerState::Idle: ++S.Idle; break;
			case EOSRMSDiggerState::MovingToTarget: ++S.Moving; break;
			case EOSRMSDiggerState::Digging: ++S.Digging; break;
			default: ++S.Dropoff; break;
			}
		}
		S.Actors = World->GetActorCount();
	}
	if (AOSRMSDigManager* Mgr = FindManager())
	{
		S.Pending = Mgr->GetPendingCount();
		S.Claimed = Mgr->GetClaimedCount();
		S.Available = Mgr->GetAvailableCount();
		S.DugTotal = Mgr->GetTotalDug();
		S.TimeScale = Mgr->GetTimeScale();
	}
	S.BlocksPerSecond = double(Counters.BlocksDug) / Elapsed;
	S.DeliveredPerSecond = double(Counters.DeliveredE) / Elapsed;
	S.DiggerTickMs = Counters.DiggerTickSeconds / Frames * 1000.0;
	S.RequestTargetMs = Counters.RequestTargetSeconds / Frames * 1000.0;
	S.RequestCalls = double(Counters.RequestTargetCalls) / Frames;
	S.RequestFailed = double(Counters.RequestTargetFailed) / Frames;
	S.ManagerMs = Counters.ManagerTickSeconds / Frames * 1000.0;
	S.ChunkRebuildsPerSecond = double(Counters.ChunkRebuilds) / Elapsed;

	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	S.Removed = Voxel.GetRemovedCount();
	S.EditMemoryMb = double(Voxel.GetEditMemoryBytes()) / (1024.0 * 1024.0);
	S.Known = OSRMSGetKnowledge().GetKnownCount();
	S.KnownMemoryMb = double(OSRMSGetKnowledge().GetMemoryBytes()) / (1024.0 * 1024.0);
	S.ProcessMemoryMb = double(FPlatformMemory::GetStats().UsedPhysical) / (1024.0 * 1024.0);

	LastSample = S;
	if (bReporting)
	{
		AppendReportRow(S);
	}
	ResetInterval(NowSeconds);
}

void AOSRMSDevRunner::AppendReportRow(const FDevSample& S) const
{
	AppendToFile(ReportPath, FString::Printf(
		TEXT("%.0f,%.1f,%.2f,%.1f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%lld,%.2f,%.1f,%.3f,%.3f,%.2f,%.2f,%.3f,%.1f,%d,%.0f,%d,%.1f,%lld,%.1f,%.0f\n"),
		S.TimeSeconds, S.Fps, S.FrameMsAvg, S.FrameMsMax, S.Slow33, S.Slow50,
		S.Diggers, S.Idle, S.Moving, S.Digging, S.Dropoff, S.Pending, S.Claimed, S.Available, S.DugTotal,
		S.BlocksPerSecond, S.DeliveredPerSecond,
		S.DiggerTickMs, S.RequestTargetMs, S.RequestCalls, S.RequestFailed, S.ManagerMs, S.ChunkRebuildsPerSecond,
		S.Actors, S.TimeScale, S.Removed, S.EditMemoryMb, S.Known, S.KnownMemoryMb, S.ProcessMemoryMb));
}

void AOSRMSDevRunner::UpdateHud(double LiveDeltaSeconds)
{
	if (!GEngine)
	{
		return;
	}
	const FDevSample& S = LastSample;
	FString Text = FString::Printf(TEXT("OSRMS DEV | live %.0f fps | last second: %.0f fps, avg %.1f ms, worst %.1f ms\n"),
		1.0 / FMath::Max(LiveDeltaSeconds, 0.0001), S.Fps, S.FrameMsAvg, S.FrameMsMax);
	Text += FString::Printf(TEXT("Diggers %d: idle %d, walking %d, digging %d, to HIVE %d | time scale %.0fx\n"),
		S.Diggers, S.Idle, S.Moving, S.Digging, S.Dropoff, S.TimeScale);
	Text += FString::Printf(TEXT("Tasks: pending %d, claimed %d | dug %lld | %.1f blocks/s\n"), S.Pending, S.Claimed, S.DugTotal, S.BlocksPerSecond);
	Text += FString::Printf(TEXT("Cost per frame: Digger ticks %.2f ms (of which target search %.2f ms, %.0f calls) | manager %.2f ms | chunk rebuilds %.1f/s\n"),
		S.DiggerTickMs, S.RequestTargetMs, S.RequestCalls, S.ManagerMs, S.ChunkRebuildsPerSecond);
	if (bReporting)
	{
		Text += FString::Printf(TEXT("Report %s: %.0f s\n"), *ReportName, FPlatformTime::Seconds() - ReportStartSeconds);
	}
	GEngine->AddOnScreenDebugMessage(HudKey, 1.5f, FColor::Yellow, Text);
}

void AOSRMSDevRunner::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	const double Start = FPlatformTime::Seconds();
	const double Budget = double(CVarQueueBudgetMs.GetValueOnGameThread()) * 0.001;
	if (SpawnRemaining > 0)
	{
		ProcessSpawns(Start, Budget);
	}
	if (DigCursor < DigQueue.Num())
	{
		ProcessDigQueue(Start, Budget);
	}

	if (bReporting || bHud)
	{
		const double Dt = double(FApp::GetDeltaTime());
		++IntervalFrames;
		IntervalDtSum += Dt;
		IntervalDtMax = FMath::Max(IntervalDtMax, Dt);
		if (Dt > 0.0333) { ++IntervalSlow33; }
		if (Dt > 0.05) { ++IntervalSlow50; }
		if (bReporting)
		{
			++TotalFrames;
			TotalDtSum += Dt;
			TotalDtMax = FMath::Max(TotalDtMax, Dt);
			if (Dt > 0.0333) { ++TotalSlow33; }
			if (Dt > 0.05) { ++TotalSlow50; }
		}

		const FOSRMSDevCounters& HitchCounters = OSRMSGetDevCounters();
		if (bReporting && Dt > 0.1)
		{
			const double DiggerMs = (HitchCounters.DiggerTickSeconds - PrevDiggerSeconds) * 1000.0;
			const double RequestMs = (HitchCounters.RequestTargetSeconds - PrevRequestSeconds) * 1000.0;
			const double ManagerMs = (HitchCounters.ManagerTickSeconds - PrevManagerSeconds) * 1000.0;
			const double OtherMs = FMath::Max(0.0, Dt * 1000.0 - DiggerMs - ManagerMs);
			AppendToFile(ReportPath, FString::Printf(
				TEXT("# hitch,t=%.1f,frame_ms=%.0f,digger_ticks_ms=%.0f,of_which_target_search_ms=%.0f,manager_ms=%.0f,other_ms=%.0f,spawn_left=%d,dig_queue_parts_left=%d\n"),
				FPlatformTime::Seconds() - ReportStartSeconds, Dt * 1000.0, DiggerMs, RequestMs, ManagerMs, OtherMs,
				SpawnRemaining, DigQueue.Num() - DigCursor));
		}
		PrevDiggerSeconds = HitchCounters.DiggerTickSeconds;
		PrevRequestSeconds = HitchCounters.RequestTargetSeconds;
		PrevManagerSeconds = HitchCounters.ManagerTickSeconds;

		const double Now = FPlatformTime::Seconds();
		if (Now >= NextSampleSeconds)
		{
			TakeSample(Now);
		}
		if (bReporting && ReportDuration > 0.0 && (Now - ReportStartSeconds) >= ReportDuration)
		{
			StopReport();
		}
		if (bHud)
		{
			UpdateHud(Dt);
		}
	}

	TickScenario(FPlatformTime::Seconds());
}

void AOSRMSDevRunner::RunConsole(const TCHAR* Command) const
{
	IConsoleManager::Get().ProcessUserConsoleInput(Command, *GLog, GetWorld());
}

bool AOSRMSDevRunner::IsScenarioActive() const
{
	return ScenarioPhase != EScenarioPhase::None;
}

void AOSRMSDevRunner::GetSurfaceRange(int32 MinX, int32 MinY, int32 SizeX, int32 SizeY, int32& OutLowestTop, int32& OutHighestTop) const
{
	const FOSRMSVoxelWorld& Voxel = OSRMSGetDebugVoxelWorld();
	OutLowestTop = MAX_int32;
	OutHighestTop = MIN_int32;
	for (int32 X = MinX; X <= MinX + SizeX; X += 2)
	{
		for (int32 Y = MinY; Y <= MinY + SizeY; Y += 2)
		{
			const FVector Direction(double(X) + 0.5, double(Y) + 0.5, Voxel.GetBaseRadius());
			const FVector Point = Direction.GetSafeNormal() * Voxel.GetSurfaceRadius(Direction);
			const int32 Top = FMath::FloorToInt(Point.Z);
			OutLowestTop = FMath::Min(OutLowestTop, Top);
			OutHighestTop = FMath::Max(OutHighestTop, Top);
		}
	}
}

void AOSRMSDevRunner::QueueDigSurface(int32 MinX, int32 MinY, int32 SizeX, int32 SizeY, int32 DepthLayers)
{
	if (SizeX <= 0 || SizeY <= 0)
	{
		UE_LOG(LogOSRMSVoxel, Warning, TEXT("SizeX and SizeY must be positive."));
		return;
	}
	const int32 Depth = FMath::Clamp(DepthLayers, 1, 2000);
	int32 LowestTop = 0;
	int32 HighestTop = 0;
	GetSurfaceRange(MinX, MinY, SizeX, SizeY, LowestTop, HighestTop);
	const int32 MinZ = LowestTop - Depth + 1;
	const int32 SizeZ = HighestTop - MinZ + 2;
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Surface between Z %d and %d; digging Z %d to %d."), LowestTop, HighestTop, MinZ, HighestTop + 1);
	QueueDigBox(FOSRMSBlockCoord(MinX, MinY, MinZ), FIntVector(SizeX, SizeY, SizeZ));
}

void AOSRMSDevRunner::QueueSealedBox(int32 MinX, int32 MinY, int32 SizeX, int32 SizeY, int32 SizeZ, int32 DepthBelowSurface)
{
	if (SizeX <= 0 || SizeY <= 0 || SizeZ <= 0)
	{
		UE_LOG(LogOSRMSVoxel, Warning, TEXT("The size of the box must be positive."));
		return;
	}
	int32 LowestTop = 0;
	int32 HighestTop = 0;
	GetSurfaceRange(MinX, MinY, SizeX, SizeY, LowestTop, HighestTop);
	const int32 TopZ = LowestTop - FMath::Max(DepthBelowSurface, 1);
	const int32 MinZ = TopZ - SizeZ + 1;
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Sealed box: Z %d to %d, at least %d blocks below the lowest surface point."), MinZ, TopZ, DepthBelowSurface);
	QueueDigBox(FOSRMSBlockCoord(MinX, MinY, MinZ), FIntVector(SizeX, SizeY, SizeZ));
}

void AOSRMSDevRunner::StartScenarios(const TArray<FScenarioRun>& Runs)
{
	if (Runs.IsEmpty())
	{
		return;
	}
	if (ScenarioPhase != EScenarioPhase::None)
	{
		UE_LOG(LogOSRMSVoxel, Warning, TEXT("A scenario is already running. Use OSRMS.Dev.Scenario stop to cancel it."));
		return;
	}
	if (bReporting)
	{
		StopReport();
	}
	CancelQueues();
	ScenarioRuns = Runs;
	ScenarioIndex = 0;
	ScenarioPhase = EScenarioPhase::Setup;
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Scenario started: %d run(s). Keep the game window in front. OSRMS.Dev.Scenario stop cancels."), Runs.Num());
}

void AOSRMSDevRunner::StopScenarios()
{
	if (ScenarioPhase == EScenarioPhase::None)
	{
		UE_LOG(LogOSRMSVoxel, Warning, TEXT("No scenario is running."));
		return;
	}
	ScenarioPhase = EScenarioPhase::None;
	if (bReporting)
	{
		StopReport();
	}
	CancelQueues();
	RunConsole(TEXT("OSRMS.Digger.Clear"));
	RunConsole(TEXT("OSRMS.Digger.TimeScale 1"));
	UE_LOG(LogOSRMSVoxel, Log, TEXT("Scenario stopped."));
}

void AOSRMSDevRunner::TickScenario(double NowSeconds)
{
	if (ScenarioPhase == EScenarioPhase::None)
	{
		return;
	}
	if (!GetWorld() || !ScenarioRuns.IsValidIndex(ScenarioIndex))
	{
		ScenarioPhase = EScenarioPhase::None;
		return;
	}
	const FScenarioRun Run = ScenarioRuns[ScenarioIndex];

	switch (ScenarioPhase)
	{
	case EScenarioPhase::Setup:
	{
		UE_LOG(LogOSRMSVoxel, Log, TEXT("Scenario run %d of %d: %s"), ScenarioIndex + 1, ScenarioRuns.Num(), *Run.Name);
		CancelQueues();
		RunConsole(TEXT("OSRMS.Digger.Clear"));
		if (Run.bResetTerrain)
		{
			OSRMSGetDebugVoxelWorld().ClearEdits();
			for (TActorIterator<AOSRMSVoxelDebugChunk> It(GetWorld()); It; ++It)
			{
				It->Rebuild();
			}
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Scenario: terrain edits cleared and the terrain rebuilt."));
		}
		RunConsole(TEXT("t.MaxFPS 1000"));
		RunConsole(TEXT("r.VSync 0"));
		RunConsole(*FString::Printf(TEXT("OSRMS.Digger.MaxCount %d"), FMath::Max(1000, Run.Diggers + 10)));
		RunConsole(TEXT("OSRMS.Digger.LogDeliveries 0"));
		RunConsole(*FString::Printf(TEXT("OSRMS.Digger.TimeScale %.0f"), Run.TimeScale));
		SetHud(true);
		const TCHAR* WorkText = Run.bIdle ? TEXT("no tasks, Diggers stay idle")
			: (Run.bSealed ? TEXT("sealed box, nothing reachable") : TEXT("dig under the surface"));
		SetNote(FString::Printf(TEXT("Scenario %s: %d Diggers, %s, area %d x %d blocks, time scale %.0fx, %.0f s"),
			*Run.Name, Run.Diggers, WorkText, Run.Side, Run.Side, Run.TimeScale, Run.Seconds));
		if (!Run.bIdle)
		{
			if (Run.bSealed)
			{
				QueueSealedBox(25 + Run.OffsetX, -5, Run.Side, Run.Side, 5, 10);
			}
			else
			{
				QueueDigSurface(25 + Run.OffsetX, -5, Run.Side, Run.Side, 5);
			}
		}
		ScenarioPhase = EScenarioPhase::WaitTasks;
		ScenarioPhaseStart = NowSeconds;
		break;
	}
	case EScenarioPhase::WaitTasks:
	{
		if (DigQueue.Num() > 0)
		{
			break;
		}
		if (!Run.bIdle)
		{
			AOSRMSDigManager* Mgr = FindManager();
			if (!Mgr || Mgr->GetPendingCount() == 0)
			{
				UE_LOG(LogOSRMSVoxel, Warning, TEXT("Scenario stopped: no tasks were added."));
				StopScenarios();
				break;
			}
		}
		StartReport(Run.Name, Run.Seconds);
		QueueDiggers(Run.Diggers, FVector2D(30.0, 0.0), 3.0);
		ScenarioRunStart = NowSeconds;
		ScenarioPhase = EScenarioPhase::Running;
		break;
	}
	case EScenarioPhase::Running:
	{
		const double Elapsed = NowSeconds - ScenarioRunStart;
		AOSRMSDigManager* Mgr = FindManager();
		if (!Run.bIdle && bReporting && Elapsed > 5.0 && SpawnRemaining == 0 && Mgr
			&& Mgr->GetPendingCount() == 0 && Mgr->GetClaimedCount() == 0)
		{
			AppendToFile(ReportPath, FString::Printf(TEXT("# result,area_finished_after_seconds,%.1f\n"), Elapsed));
			StopReport();
		}
		if (!bReporting)
		{
			RunConsole(TEXT("OSRMS.Digger.Clear"));
			RunConsole(TEXT("OSRMS.Digger.TimeScale 1"));
			ScenarioPhase = EScenarioPhase::Settle;
			ScenarioPhaseStart = NowSeconds;
		}
		break;
	}
	case EScenarioPhase::Settle:
	{
		if (NowSeconds - ScenarioPhaseStart < 3.0)
		{
			break;
		}
		++ScenarioIndex;
		if (ScenarioIndex >= ScenarioRuns.Num())
		{
			ScenarioPhase = EScenarioPhase::None;
			UE_LOG(LogOSRMSVoxel, Log, TEXT("Scenario finished. The CSV files are in Saved/OSRMS/Tests."));
		}
		else
		{
			ScenarioPhase = EScenarioPhase::Setup;
		}
		break;
	}
	default:
		break;
	}
}

void AOSRMSDevRunner::ApplyIsolation() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const bool bHideDiggers = OSRMSDevIsolateHideDiggers();
	for (TActorIterator<AOSRMSDigger> It(World); It; ++It)
	{
		if (It->IsHidden() != bHideDiggers)
		{
			It->SetActorHiddenInGame(bHideDiggers);
		}
	}
	const bool bHideTerrain = OSRMSDevIsolateHideTerrain();
	for (TActorIterator<AOSRMSVoxelDebugChunk> It(World); It; ++It)
	{
		if (It->IsHidden() != bHideTerrain)
		{
			It->SetActorHiddenInGame(bHideTerrain);
		}
	}
}