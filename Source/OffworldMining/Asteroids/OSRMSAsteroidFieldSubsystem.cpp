#include "OSRMSAsteroidFieldSubsystem.h"
#include "OSRMSAsteroidFieldSettings.h"
#include "OSRMSAsteroidGenerator.h"
#include "OSRMSTargetAsteroidProxy.h"
#include "OSRMSStartZone.h"
#include "OSRMSVoxelWorld.h"
#include "EngineUtils.h"
#include "TimerManager.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogOSRMSAsteroids, Log, All);

bool UOSRMSAsteroidFieldSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && World->IsGameWorld();
}

void UOSRMSAsteroidFieldSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	if (!bAutoSpawn) { return; }
	if (!MapNameContains.IsEmpty() && !InWorld.GetMapName().Contains(MapNameContains)) { return; }

	Settings = Cast<UOSRMSAsteroidFieldSettings>(SettingsAssetPath.TryLoad());
	if (!Settings)
	{
		UE_LOG(LogOSRMSAsteroids, Warning, TEXT("No asteroid field settings found at '%s'. Field not created."), *SettingsAssetPath.ToString());
		return;
	}

	ScannerRangeMeters = Settings->ScannerRangeMeters;
	// Wait one tick, so the start zone (HIVE) has been placed.
	InWorld.GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &UOSRMSAsteroidFieldSubsystem::RebuildField));
}

void UOSRMSAsteroidFieldSubsystem::Deinitialize()
{
	ClearProxies();
	Super::Deinitialize();
}

FVector UOSRMSAsteroidFieldSubsystem::GetObserverMeters() const
{
	for (TActorIterator<AOSRMSStartZone> It(GetWorld()); It; ++It)
	{
		if (It->IsPlaced()) { return It->GetHiveCentreMeters(); }
	}
	return FVector(0.0, 0.0, Settings ? Settings->StarterRadiusMeters : 5000.0);
}

const FOSRMSAsteroidClassSetting* UOSRMSAsteroidFieldSubsystem::FindClassSetting(EOSRMSAsteroidClass Class) const
{
	if (Settings)
	{
		for (const FOSRMSAsteroidClassSetting& C : Settings->ClassSettings)
		{
			if (C.Class == Class) { return &C; }
		}
	}
	return nullptr;
}

void UOSRMSAsteroidFieldSubsystem::ClearProxies()
{
	for (AOSRMSTargetAsteroidProxy* P : Proxies)
	{
		if (IsValid(P)) { P->Destroy(); }
	}
	Proxies.Reset();
}

void UOSRMSAsteroidFieldSubsystem::UpdateScanStates()
{
	const FVector Observer = GetObserverMeters();
	for (FOSRMSAsteroidInfo& A : Active)
	{
		A.bScanned = (FVector::Dist(A.PositionMeters, Observer) - A.RadiusMeters()) <= ScannerRangeMeters;
	}
}

void UOSRMSAsteroidFieldSubsystem::RebuildField()
{
	ClearProxies();
	Active.Reset();
	if (!Settings || !GetWorld()) { return; }

	const FVector Observer = GetObserverMeters();
	UE_LOG(LogOSRMSAsteroids, Log, TEXT("Observer (HIVE) at %s meters from the asteroid centre."), *Observer.ToString());

	TArray<FOSRMSAsteroidInfo> All;
	FOSRMSAsteroidGenerator::GenerateInRange(*Settings, Observer, Settings->VisualRangeMeters, All);

	All.RemoveAll([this, &Observer](const FOSRMSAsteroidInfo& A)
		{
			const double SurfaceDistance = FVector::Dist(A.PositionMeters, Observer) - A.RadiusMeters();
			return SurfaceDistance < FMath::Max(Settings->MinDistanceMeters, Settings->MinDistanceDiameterFactor * A.DiameterMeters);
		});

	All.Sort([&Observer](const FOSRMSAsteroidInfo& A, const FOSRMSAsteroidInfo& B)
		{
			return FVector::DistSquared(A.PositionMeters, Observer) < FVector::DistSquared(B.PositionMeters, Observer);
		});
	if (All.Num() > Settings->MaxActiveAsteroids) { All.SetNum(Settings->MaxActiveAsteroids); }

	Active = MoveTemp(All);
	UpdateScanStates();

	TArray<UStaticMesh*> Meshes;
	for (const TSoftObjectPtr<UStaticMesh>& Soft : Settings->ProxyMeshes)
	{
		if (UStaticMesh* Loaded = Soft.LoadSynchronous()) { Meshes.Add(Loaded); }
	}
	if (Meshes.Num() == 0)
	{
		if (UStaticMesh* Fallback = Settings->ProxyMesh.LoadSynchronous()) { Meshes.Add(Fallback); }
	}
	if (Meshes.Num() == 0)
	{
		UE_LOG(LogOSRMSAsteroids, Warning, TEXT("No proxy meshes found. Field not shown."));
		return;
	}
	UMaterialInterface* Material = Settings->ProxyMaterial.LoadSynchronous();

	for (const FOSRMSAsteroidInfo& Info : Active)
	{
		const FVector WorldCm = Info.PositionMeters * 100.0 + OSRMSAsteroidCentreWorldCm();
		AOSRMSTargetAsteroidProxy* Proxy = GetWorld()->SpawnActor<AOSRMSTargetAsteroidProxy>(AOSRMSTargetAsteroidProxy::StaticClass(), FTransform(FRotator::ZeroRotator, WorldCm));
		if (Proxy)
		{
			UStaticMesh* Mesh = Meshes[Info.Seed % Meshes.Num()];
			const FOSRMSAsteroidClassSetting* ClassSetting = FindClassSetting(Info.Class);
			const FLinearColor Accent = ClassSetting ? ClassSetting->Color : FLinearColor::White;
			const float Strength = ClassSetting ? ClassSetting->AccentStrength : 0.0f;
			Proxy->Setup(Info, Mesh, Material, *Settings, Accent, Strength);
			Proxies.Add(Proxy);
		}
	}

	UE_LOG(LogOSRMSAsteroids, Log, TEXT("Asteroid field created: %d visible Target Asteroids."), Active.Num());
}

void UOSRMSAsteroidFieldSubsystem::SetScannerRangeMeters(double NewRange)
{
	ScannerRangeMeters = FMath::Max(NewRange, 0.0);
	UpdateScanStates();
}

void UOSRMSAsteroidFieldSubsystem::LogAsteroids() const
{
	int32 Scanned = 0;
	for (const FOSRMSAsteroidInfo& A : Active)
	{
		if (A.bScanned)
		{
			++Scanned;
			UE_LOG(LogOSRMSAsteroids, Log, TEXT("SCANNED id=%lld d=%.0f m class=%d main=%d%% Rock=%d Silicate=%d Iron=%d Carbon=%d Copper=%d Nickel=%d Titanium=%d Hydrated=%d Uranium=%d"),
				A.Id, A.DiameterMeters, int32(A.Class), A.MainPercent, A.Composition.Rock, A.Composition.SilicateRock, A.Composition.IronOre, A.Composition.Carbon,
				A.Composition.CopperOre, A.Composition.NickelMaterial, A.Composition.TitaniumMinerals, A.Composition.HydratedMinerals, A.Composition.Uranium);
		}
	}
	UE_LOG(LogOSRMSAsteroids, Log, TEXT("Scanner range %.0f m: %d of %d asteroids scanned."), ScannerRangeMeters, Scanned, Active.Num());
}

void UOSRMSAsteroidFieldSubsystem::RunSelfTest() const
{
	if (!Settings)
	{
		UE_LOG(LogOSRMSAsteroids, Warning, TEXT("Self test: no settings loaded."));
		return;
	}

	TArray<FOSRMSAsteroidInfo> A, B;
	const FIntVector MinCell(-8, -8, -8), MaxCell(7, 7, 7);
	FOSRMSAsteroidGenerator::GenerateBlock(*Settings, MinCell, MaxCell, A);
	FOSRMSAsteroidGenerator::GenerateBlock(*Settings, MinCell, MaxCell, B);

	bool bSame = A.Num() == B.Num();
	for (int32 i = 0; bSame && i < A.Num(); ++i)
	{
		bSame = A[i].Id == B[i].Id && A[i].PositionMeters.Equals(B[i].PositionMeters, 0.001) && FMath::IsNearlyEqual(A[i].DiameterMeters, B[i].DiameterMeters);
	}

	int32 Bins[5] = { 0, 0, 0, 0, 0 };
	int32 ClassCount[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
	int32 Above1km = 0, BadComposition = 0;
	double MinStarterGap = TNumericLimits<double>::Max();
	const double StarterTop = Settings->StarterRadiusMeters * (1.0 + Settings->StarterShapeAmplitude);

	for (const FOSRMSAsteroidInfo& X : A)
	{
		const double D = X.DiameterMeters;
		const int32 Bin = D < 250.0 ? 0 : D < 500.0 ? 1 : D < 1000.0 ? 2 : D < 5000.0 ? 3 : 4;
		++Bins[Bin];
		if (D > 1000.0) { ++Above1km; }
		++ClassCount[FMath::Clamp(int32(X.Class), 0, 7)];
		if (X.Composition.Sum() != 100) { ++BadComposition; }
		MinStarterGap = FMath::Min(MinStarterGap, X.PositionMeters.Size() - X.RadiusMeters() - StarterTop);
	}

	const double Share = A.Num() > 0 ? 100.0 * Above1km / A.Num() : 0.0;
	const double Limit = Settings->TotalAsteroidCount > 0 ? 100.0 * double(Settings->MaxAsteroidsAbove1km) / double(Settings->TotalAsteroidCount) : 0.0;

	UE_LOG(LogOSRMSAsteroids, Log, TEXT("SELF TEST: %d asteroids. Repeatable: %s."), A.Num(), bSame ? TEXT("YES") : TEXT("NO"));
	UE_LOG(LogOSRMSAsteroids, Log, TEXT("Sizes: <250m=%d, 250-500m=%d, 500m-1km=%d, 1-5km=%d, 5-10km=%d"), Bins[0], Bins[1], Bins[2], Bins[3], Bins[4]);
	UE_LOG(LogOSRMSAsteroids, Log, TEXT("Above 1 km: %.2f%% (limit %.2f%%) -> %s"), Share, Limit, Share <= Limit ? TEXT("OK") : TEXT("TOO MANY"));
	UE_LOG(LogOSRMSAsteroids, Log, TEXT("Classes: Iron=%d, Copper=%d, Carbon=%d"), ClassCount[0], ClassCount[1], ClassCount[2]);
	UE_LOG(LogOSRMSAsteroids, Log, TEXT("Compositions not summing to 100: %d. Smallest gap to Starter Asteroid: %.0f m."), BadComposition, MinStarterGap);
}

static void OSRMSRunAsteroidCommand(UWorld* World, TFunctionRef<void(UOSRMSAsteroidFieldSubsystem&)> Fn)
{
	if (UOSRMSAsteroidFieldSubsystem* Sub = World ? World->GetSubsystem<UOSRMSAsteroidFieldSubsystem>() : nullptr)
	{
		Fn(*Sub);
	}
}

static FAutoConsoleCommandWithWorldAndArgs GOSRMSAsteroidScanRangeCmd(
	TEXT("osrms.asteroids.scanrange"),
	TEXT("Optional argument: scanner range in meters. Logs the scanned asteroids."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			OSRMSRunAsteroidCommand(World, [&Args](UOSRMSAsteroidFieldSubsystem& Sub)
				{
					if (Args.Num() > 0) { Sub.SetScannerRangeMeters(FCString::Atod(*Args[0])); }
					Sub.LogAsteroids();
				});
		}));

static FAutoConsoleCommandWithWorldAndArgs GOSRMSAsteroidTestCmd(
	TEXT("osrms.asteroids.test"),
	TEXT("Generates a block of cells and checks repeatability, size shares and compositions."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			OSRMSRunAsteroidCommand(World, [](UOSRMSAsteroidFieldSubsystem& Sub) { Sub.RunSelfTest(); });
		}));