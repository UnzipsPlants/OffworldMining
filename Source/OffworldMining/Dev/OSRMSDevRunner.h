#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OSRMSVoxelWorld.h"
#include "OSRMSDevRunner.generated.h"

class AOSRMSDigManager;

/**
 * Developer mode: runs test jobs over several frames (spawning many Diggers, queueing a large dig area),
 * and measures the game (on-screen meter and CSV report). Spawned by the OSRMS.Dev.* console commands.
 * Only for testing, not part of the game.
 */
UCLASS(NotPlaceable)
class AOSRMSDevRunner : public AActor
{
	GENERATED_BODY()

public:
	AOSRMSDevRunner();

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// True when the developer mode is on (OSRMS.Dev.Enabled 1, or the command line option -OSRMSDev).
	static bool IsDevEnabled();
	static AOSRMSDevRunner* FindOrCreate(UWorld* World);

	// Spawns Count Diggers on a grid on the surface, in batches over several frames.
	void QueueDiggers(int32 Count, const FVector2D& OriginMeters, double SpacingMeters);

	// Adds a box of blocks to the dig task list, in sub-boxes over several frames.
	void QueueDigBox(const FOSRMSBlockCoord& Min, const FIntVector& Size);

	void CancelQueues();
	void LogStatus() const;

	// Measuring.
	void StartReport(const FString& ScenarioName, double DurationSeconds);
	void StopReport();
	void SetNote(const FString& InNote);
	void SetHud(bool bInHud);
	bool IsReporting() const { return bReporting; }

	// Scenarios (Part 3): fully automatic test runs.
	struct FScenarioRun
	{
		FString Name;
		bool bSealed = false;
		bool bIdle = false;
		int32 Diggers = 100;
		int32 Side = 40;
		int32 OffsetX = 0;
		bool bResetTerrain = true;
		float TimeScale = 1.0f;
		double Seconds = 30.0;
	};

	void StartScenarios(const TArray<FScenarioRun>& Runs);
	void StopScenarios();
	bool IsScenarioActive() const;
	void QueueDigSurface(int32 MinX, int32 MinY, int32 SizeX, int32 SizeY, int32 DepthLayers);
	void QueueSealedBox(int32 MinX, int32 MinY, int32 SizeX, int32 SizeY, int32 SizeZ, int32 DepthBelowSurface);

private:
	struct FDigSubBox
	{
		FOSRMSBlockCoord Min;
		FIntVector Size;
	};

	struct FDevSample
	{
		double TimeSeconds = 0.0;
		double Fps = 0.0;
		double FrameMsAvg = 0.0;
		double FrameMsMax = 0.0;
		int32 Slow33 = 0;
		int32 Slow50 = 0;
		int32 Diggers = 0;
		int32 Idle = 0;
		int32 Moving = 0;
		int32 Digging = 0;
		int32 Dropoff = 0;
		int32 Pending = 0;
		int32 Claimed = 0;
		int32 Available = 0;
		int64 DugTotal = 0;
		double BlocksPerSecond = 0.0;
		double DeliveredPerSecond = 0.0;
		double DiggerTickMs = 0.0;
		double RequestTargetMs = 0.0;
		double RequestCalls = 0.0;
		double RequestFailed = 0.0;
		double ManagerMs = 0.0;
		double ChunkRebuildsPerSecond = 0.0;
		int32 Actors = 0;
		double TimeScale = 1.0;
		int32 Removed = 0;
		double EditMemoryMb = 0.0;
		int64 Known = 0;
		double KnownMemoryMb = 0.0;
		double ProcessMemoryMb = 0.0;
	};

	AOSRMSDigManager* GetOrCreateManager();
	AOSRMSDigManager* FindManager();
	void ProcessSpawns(double StartSeconds, double BudgetSeconds);
	void ProcessDigQueue(double StartSeconds, double BudgetSeconds);

	void ResetInterval(double NowSeconds);
	void TakeSample(double NowSeconds);
	void AppendReportRow(const FDevSample& Sample) const;
	void UpdateHud(double LiveDeltaSeconds);

	enum class EScenarioPhase : uint8
	{
		None,
		Setup,
		WaitTasks,
		Running,
		Settle
	};

	void GetSurfaceRange(int32 MinX, int32 MinY, int32 SizeX, int32 SizeY, int32& OutLowestTop, int32& OutHighestTop) const;
	void TickScenario(double NowSeconds);
	void RunConsole(const TCHAR* Command) const;
	void ApplyIsolation() const;

	TWeakObjectPtr<AOSRMSDigManager> Manager;

	int32 SpawnRemaining = 0;
	int32 SpawnIndex = 0;
	int32 SpawnTotal = 0;
	int32 SpawnColumns = 1;
	FVector2D SpawnOrigin = FVector2D::ZeroVector;
	double SpawnSpacing = 3.0;

	TArray<FDigSubBox> DigQueue;
	int32 DigCursor = 0;
	int64 DigAddedTotal = 0;
	int64 DigSkippedTotal = 0;

	bool bReporting = false;
	bool bHud = false;
	FString ReportPath;
	FString ReportName;
	FString Note;
	double ReportStartSeconds = 0.0;
	double ReportDuration = 0.0;
	double LastSampleSeconds = 0.0;
	double NextSampleSeconds = 0.0;

	int32 IntervalFrames = 0;
	double IntervalDtSum = 0.0;
	double IntervalDtMax = 0.0;
	int32 IntervalSlow33 = 0;
	int32 IntervalSlow50 = 0;

	int64 TotalFrames = 0;
	double TotalDtSum = 0.0;
	double TotalDtMax = 0.0;
	int64 TotalSlow33 = 0;
	int64 TotalSlow50 = 0;

	FDevSample LastSample;

	TArray<FScenarioRun> ScenarioRuns;
	int32 ScenarioIndex = 0;
	EScenarioPhase ScenarioPhase = EScenarioPhase::None;
	double ScenarioPhaseStart = 0.0;
	double ScenarioRunStart = 0.0;
	double PrevDiggerSeconds = 0.0;
	double PrevRequestSeconds = 0.0;
	double PrevManagerSeconds = 0.0;
};