// DEV-03 Starter test environment: starter setup of rocket, HIVE and starter robots.

#include "OSRMSStarterSetupSubsystem.h"

#include "OSRMSRobotPlaceholder.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "UObject/Package.h"

DEFINE_LOG_CATEGORY_STATIC(LogOSRMSStart, Log, All);

bool UOSRMSStarterSetupSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

USceneComponent* UOSRMSStarterSetupSubsystem::FindMarker(const AActor* Actor, FName MarkerName)
{
	if (!Actor || MarkerName.IsNone())
	{
		return nullptr;
	}

	TInlineComponentArray<USceneComponent*> Components;
	Actor->GetComponents(Components);
	for (USceneComponent* Component : Components)
	{
		if (Component && Component->GetFName() == MarkerName)
		{
			return Component;
		}
	}
	return nullptr;
}

AOSRMSRobotPlaceholder* UOSRMSStarterSetupSubsystem::SpawnRobotPlaceholder(UWorld& World, const FTransform& ExitTransform, FName Role, const FVector& LocalOffset) const
{
	// The cube mesh has its pivot in the middle (100 uu); place its underside at the height of the marker.
	const FVector LocalPosition = LocalOffset + FVector(0.f, 0.f, 50.f * RobotPlaceholderScale.Z);
	const FVector WorldPosition = ExitTransform.TransformPosition(LocalPosition);
	const FTransform SpawnTransform(ExitTransform.GetRotation(), WorldPosition, RobotPlaceholderScale);

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	AOSRMSRobotPlaceholder* Robot = World.SpawnActor<AOSRMSRobotPlaceholder>(AOSRMSRobotPlaceholder::StaticClass(), SpawnTransform, Params);
	if (Robot)
	{
		Robot->RobotRole = Role;
		UE_LOG(LogOSRMSStart, Log, TEXT("DEV-03: %s placeholder placed at %s (%s)."), *Role.ToString(), *WorldPosition.ToString(), *Robot->GetName());
	}
	else
	{
		UE_LOG(LogOSRMSStart, Error, TEXT("DEV-03: %s placeholder could not be placed."), *Role.ToString());
	}
	return Robot;
}

void UOSRMSStarterSetupSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	const FString MapPackage = UWorld::RemovePIEPrefix(InWorld.GetPackage()->GetName());
	if (TargetMap.IsEmpty() || MapPackage != TargetMap)
	{
		return;
	}

	UE_LOG(LogOSRMSStart, Log, TEXT("DEV-03: starter setup for map %s."), *MapPackage);

	UClass* RocketCls = RocketClass.TryLoadClass<AActor>();
	UClass* HIVECls = HIVEClass.TryLoadClass<AActor>();
	if (!RocketCls || !HIVECls)
	{
		UE_LOG(LogOSRMSStart, Error, TEXT("DEV-03: class not loaded (RocketClass=%s, HIVEClass=%s)."), *RocketClass.ToString(), *HIVEClass.ToString());
		return;
	}

	// Find the existing HIVE placeholder in the map; it is not moved.
	AActor* HIVE = nullptr;
	int32 HIVECount = 0;
	for (TActorIterator<AActor> It(&InWorld, HIVECls); It; ++It)
	{
		if (!HIVE)
		{
			HIVE = *It;
		}
		++HIVECount;
	}
	if (!HIVE)
	{
		UE_LOG(LogOSRMSStart, Error, TEXT("DEV-03: no actor of %s found in the map; no setup placed."), *HIVECls->GetName());
		return;
	}
	if (HIVECount > 1)
	{
		UE_LOG(LogOSRMSStart, Warning, TEXT("DEV-03: %d HIVE actors found; using %s."), HIVECount, *HIVE->GetName());
	}

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	// A rocket that is already in the map is used and not moved.
	AActor* Rocket = nullptr;
	for (TActorIterator<AActor> It(&InWorld, RocketCls); It; ++It)
	{
		Rocket = *It;
		break;
	}

	if (Rocket)
	{
		UE_LOG(LogOSRMSStart, Log, TEXT("DEV-03: existing rocket %s used (not moved)."), *Rocket->GetName());
	}
	else
	{
		// Step 1: temporary rocket at the origin to determine the position of the HIVE marker relative to the rocket root.
		AActor* Probe = InWorld.SpawnActor<AActor>(RocketCls, FTransform::Identity, Params);
		const USceneComponent* ProbeMarker = FindMarker(Probe, HIVEMarkerName);
		if (!ProbeMarker)
		{
			UE_LOG(LogOSRMSStart, Error, TEXT("DEV-03: marker %s not found in %s; no rocket placed."), *HIVEMarkerName.ToString(), *RocketCls->GetName());
			if (Probe)
			{
				Probe->Destroy();
			}
			return;
		}
		const FTransform MarkerRelative = ProbeMarker->GetComponentTransform().GetRelativeTransform(Probe->GetActorTransform());
		Probe->Destroy();

		// Step 2: place the rocket so that the HIVE marker coincides with the position and rotation of the HIVE actor.
		const FTransform HIVETransform(HIVE->GetActorQuat(), HIVE->GetActorLocation());
		const FTransform RocketTransform = MarkerRelative.Inverse() * HIVETransform;
		Rocket = InWorld.SpawnActor<AActor>(RocketCls, RocketTransform, Params);
		if (!Rocket)
		{
			UE_LOG(LogOSRMSStart, Error, TEXT("DEV-03: rocket could not be placed."));
			return;
		}
		UE_LOG(LogOSRMSStart, Log, TEXT("DEV-03: rocket %s placed at %s."), *Rocket->GetName(), *Rocket->GetActorLocation().ToString());
	}

	// Check: distance between the HIVE marker and the HIVE actor.
	if (const USceneComponent* HIVEMarker = FindMarker(Rocket, HIVEMarkerName))
	{
		const double Distance = FVector::Dist(HIVEMarker->GetComponentLocation(), HIVE->GetActorLocation());
		UE_LOG(LogOSRMSStart, Log, TEXT("DEV-03: distance from %s to HIVE actor: %.1f cm."), *HIVEMarkerName.ToString(), Distance);
	}
	else
	{
		UE_LOG(LogOSRMSStart, Warning, TEXT("DEV-03: marker %s is missing in %s."), *HIVEMarkerName.ToString(), *Rocket->GetName());
	}

	// Check: presence of the resource input (registration only, no functionality).
	if (const USceneComponent* InputMarker = FindMarker(Rocket, ResourceInputMarkerName))
	{
		UE_LOG(LogOSRMSStart, Log, TEXT("DEV-03: %s present at %s."), *ResourceInputMarkerName.ToString(), *InputMarker->GetComponentLocation().ToString());
	}
	else
	{
		UE_LOG(LogOSRMSStart, Warning, TEXT("DEV-03: marker %s is missing in %s."), *ResourceInputMarkerName.ToString(), *Rocket->GetName());
	}

	// Starter robots visible at the robot exit.
	const USceneComponent* ExitMarker = FindMarker(Rocket, RobotExitMarkerName);
	if (!ExitMarker)
	{
		UE_LOG(LogOSRMSStart, Error, TEXT("DEV-03: marker %s is missing in %s; no robots placed."), *RobotExitMarkerName.ToString(), *Rocket->GetName());
		return;
	}
	const FTransform ExitTransform(ExitMarker->GetComponentQuat(), ExitMarker->GetComponentLocation());
	SpawnRobotPlaceholder(InWorld, ExitTransform, TEXT("Digger"), DiggerOffset);
	SpawnRobotPlaceholder(InWorld, ExitTransform, TEXT("Builder"), BuilderOffset);
}