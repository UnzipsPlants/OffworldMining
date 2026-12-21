#include "OSRMSDevStats.h"

#include "OSRMSDevRunner.h"
#include "HAL/IConsoleManager.h"

FOSRMSDevCounters& OSRMSGetDevCounters()
{
	static FOSRMSDevCounters Counters;
	return Counters;
}

#if !UE_BUILD_SHIPPING
namespace
{
	TAutoConsoleVariable<int32> CVarIsolateNoTransform(
		TEXT("OSRMS.Dev.Isolate.NoTransform"), 0,
		TEXT("1 = Diggers no longer move their actor (the logic keeps running). Measures the cost of moving actors."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarIsolateNoDiggerTick(
		TEXT("OSRMS.Dev.Isolate.NoDiggerTick"), 0,
		TEXT("1 = Digger ticks do nothing. Measures the cost of the actors alone."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarIsolateNoChunkRebuild(
		TEXT("OSRMS.Dev.Isolate.NoChunkRebuild"), 0,
		TEXT("1 = dug blocks no longer rebuild the terrain meshes. Measures the cost of the rebuilds."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarIsolateHideDiggers(
		TEXT("OSRMS.Dev.Isolate.HideDiggers"), 0,
		TEXT("1 = Digger actors are hidden. Measures the cost of drawing them."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarIsolateHideTerrain(
		TEXT("OSRMS.Dev.Isolate.HideTerrain"), 0,
		TEXT("1 = the terrain chunks are hidden. Measures the cost of drawing the terrain."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarIsolateOldTargetSearch(
		TEXT("OSRMS.Dev.Isolate.OldTargetSearch"), 0,
		TEXT("1 = target search scans all pending blocks (the original method). For comparing before and after Part 5."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarVerifyTargetSearch(
		TEXT("OSRMS.Dev.Verify.TargetSearch"), 0,
		TEXT("1 = every target search is also done with the original method and compared. Differences are logged as warnings."),
		ECVF_Default);

	bool IsSwitchedOn(const TAutoConsoleVariable<int32>& Variable)
	{
		return AOSRMSDevRunner::IsDevEnabled() && Variable.GetValueOnGameThread() != 0;
	}

	FAutoConsoleCommand GOSRMSDevIsolateReset(
		TEXT("OSRMS.Dev.Isolate.Reset"),
		TEXT("Switches all OSRMS.Dev.Isolate.* switches off."),
		FConsoleCommandDelegate::CreateLambda([]()
			{
				CVarIsolateNoTransform.AsVariable()->Set(TEXT("0"), ECVF_SetByConsole);
				CVarIsolateNoDiggerTick.AsVariable()->Set(TEXT("0"), ECVF_SetByConsole);
				CVarIsolateNoChunkRebuild.AsVariable()->Set(TEXT("0"), ECVF_SetByConsole);
				CVarIsolateHideDiggers.AsVariable()->Set(TEXT("0"), ECVF_SetByConsole);
				CVarIsolateHideTerrain.AsVariable()->Set(TEXT("0"), ECVF_SetByConsole);
				CVarIsolateOldTargetSearch.AsVariable()->Set(TEXT("0"), ECVF_SetByConsole);
				CVarVerifyTargetSearch.AsVariable()->Set(TEXT("0"), ECVF_SetByConsole);
			}));
}
#endif

bool OSRMSDevIsolateNoTransform()
{
#if UE_BUILD_SHIPPING
	return false;
#else
	return IsSwitchedOn(CVarIsolateNoTransform);
#endif
}

bool OSRMSDevIsolateNoDiggerTick()
{
#if UE_BUILD_SHIPPING
	return false;
#else
	return IsSwitchedOn(CVarIsolateNoDiggerTick);
#endif
}

bool OSRMSDevIsolateNoChunkRebuild()
{
#if UE_BUILD_SHIPPING
	return false;
#else
	return IsSwitchedOn(CVarIsolateNoChunkRebuild);
#endif
}

bool OSRMSDevIsolateHideDiggers()
{
#if UE_BUILD_SHIPPING
	return false;
#else
	return IsSwitchedOn(CVarIsolateHideDiggers);
#endif
}

bool OSRMSDevIsolateHideTerrain()
{
#if UE_BUILD_SHIPPING
	return false;
#else
	return IsSwitchedOn(CVarIsolateHideTerrain);
#endif
}

bool OSRMSDevUseOldTargetSearch()
{
#if UE_BUILD_SHIPPING
	return false;
#else
	return IsSwitchedOn(CVarIsolateOldTargetSearch);
#endif
}

bool OSRMSDevVerifyTargetSearch()
{
#if UE_BUILD_SHIPPING
	return false;
#else
	return IsSwitchedOn(CVarVerifyTargetSearch);
#endif
}

FString OSRMSDevDescribeIsolation()
{
	FString Text;
	if (OSRMSDevIsolateNoTransform()) { Text += TEXT("NoTransform "); }
	if (OSRMSDevIsolateNoDiggerTick()) { Text += TEXT("NoDiggerTick "); }
	if (OSRMSDevIsolateNoChunkRebuild()) { Text += TEXT("NoChunkRebuild "); }
	if (OSRMSDevIsolateHideDiggers()) { Text += TEXT("HideDiggers "); }
	if (OSRMSDevIsolateHideTerrain()) { Text += TEXT("HideTerrain "); }
	if (OSRMSDevUseOldTargetSearch()) { Text += TEXT("OldTargetSearch "); }
	if (OSRMSDevVerifyTargetSearch()) { Text += TEXT("VerifyTargetSearch "); }
	return Text.IsEmpty() ? FString(TEXT("none")) : Text.TrimEnd();
}