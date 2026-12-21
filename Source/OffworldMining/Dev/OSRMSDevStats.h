#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformTime.h"

// Counters for the developer mode. Written by the game code, read and reset by AOSRMSDevRunner once per second.
struct FOSRMSDevCounters
{
	double DiggerTickSeconds = 0.0;
	int32 DiggerTicks = 0;
	double RequestTargetSeconds = 0.0;
	int32 RequestTargetCalls = 0;
	int32 RequestTargetFailed = 0;
	double ManagerTickSeconds = 0.0;
	int32 ChunkRebuilds = 0;
	int64 BlocksDug = 0;
	int64 DeliveredE = 0;
	int32 Deliveries = 0;
};

FOSRMSDevCounters& OSRMSGetDevCounters();

// Adds the time of its scope to a total.
class FOSRMSDevTimer
{
public:
	explicit FOSRMSDevTimer(double& InTotal) : Total(InTotal), Start(FPlatformTime::Seconds()) {}
	~FOSRMSDevTimer() { Total += FPlatformTime::Seconds() - Start; }

private:
	double& Total;
	double Start;
};

// Isolation switches (Part 4). They return false in a Shipping build and when the developer mode is off.
bool OSRMSDevIsolateNoTransform();
bool OSRMSDevIsolateNoDiggerTick();
bool OSRMSDevIsolateNoChunkRebuild();
bool OSRMSDevIsolateHideDiggers();
bool OSRMSDevIsolateHideTerrain();
FString OSRMSDevDescribeIsolation();

bool OSRMSDevUseOldTargetSearch();
bool OSRMSDevVerifyTargetSearch();