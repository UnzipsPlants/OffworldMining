#include "OSRMSRotationSubsystem.h"

#include "OSRMSStarSky.h"
#include "OSRMSSun.h"
#include "OSRMSTargetAsteroidProxy.h"
#include "OSRMSVoxelWorld.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"

DEFINE_LOG_CATEGORY_STATIC(LogOSRMSRotation, Log, All);

bool UOSRMSRotationSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UOSRMSRotationSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UOSRMSRotationSubsystem, STATGROUP_Tickables);
}

void UOSRMSRotationSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	// Only maps with an OSRMSSun rotate.
	TActorIterator<AOSRMSSun> SunIt(GetWorld());
	if (!SunIt)
	{
		return;
	}

	const double PeriodSeconds = FMath::Max(RotationPeriodHours, 0.001) * 3600.0;
	AngleDegrees = FMath::Fmod(AngleDegrees + 360.0 * DeltaTime * TimeScale / PeriodSeconds, 360.0);

	const double Tilt = FMath::DegreesToRadians(AxisTiltDegrees);
	const double Azimuth = FMath::DegreesToRadians(AxisAzimuthDegrees);
	const FVector Axis(FMath::Sin(Tilt) * FMath::Cos(Azimuth), FMath::Sin(Tilt) * FMath::Sin(Azimuth), FMath::Cos(Tilt));
	const FQuat Rotation(Axis, FMath::DegreesToRadians(AngleDegrees));

	auto BaseOf = [this](AActor* Actor) -> FTransform
		{
			if (const FTransform* Found = BaseTransforms.Find(Actor))
			{
				return *Found;
			}
			return BaseTransforms.Add(Actor, Actor->GetActorTransform());
		};

	// Sun: the light and the disc are attached to the actor, so they follow its rotation.
	SunIt->SetActorRotation(Rotation * BaseOf(*SunIt).GetRotation());

	// Stars: the material receives the rotated axes.
	auto ToColor = [](const FVector& V)
		{
			return FLinearColor(static_cast<float>(V.X), static_cast<float>(V.Y), static_cast<float>(V.Z), 0.0f);
		};

	for (TActorIterator<AOSRMSStarSky> It(GetWorld()); It; ++It)
	{
		UStaticMeshComponent* Mesh = It->FindComponentByClass<UStaticMeshComponent>();
		UMaterialInstanceDynamic* Material = Mesh ? Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0)) : nullptr;
		if (Material)
		{
			Material->SetVectorParameterValue(TEXT("SkyAxisX"), ToColor(Rotation.RotateVector(FVector(1.0, 0.0, 0.0))));
			Material->SetVectorParameterValue(TEXT("SkyAxisY"), ToColor(Rotation.RotateVector(FVector(0.0, 1.0, 0.0))));
			Material->SetVectorParameterValue(TEXT("SkyAxisZ"), ToColor(Rotation.RotateVector(FVector(0.0, 0.0, 1.0))));
		}
	}

	// Target asteroids: rotate around the centre of the starter asteroid.
	const FVector Centre = OSRMSAsteroidCentreWorldCm();
	for (TActorIterator<AOSRMSTargetAsteroidProxy> It(GetWorld()); It; ++It)
	{
		const FTransform Base = BaseOf(*It);
		if (USceneComponent* Root = It->GetRootComponent())
		{
			Root->SetMobility(EComponentMobility::Movable);
		}
		It->SetActorLocationAndRotation(Centre + Rotation.RotateVector(Base.GetLocation() - Centre), Rotation * Base.GetRotation());
	}
}

void UOSRMSRotationSubsystem::SetTimeScale(double NewTimeScale)
{
	TimeScale = FMath::Max(NewTimeScale, 0.0);
}

void UOSRMSRotationSubsystem::LogStatus() const
{
	UE_LOG(LogOSRMSRotation, Log, TEXT("Angle %.2f degrees, time scale %.1f, period %.1f hours."), AngleDegrees, TimeScale, RotationPeriodHours);
}

static FAutoConsoleCommandWithWorldAndArgs GOSRMSRotationTimeScaleCmd(
	TEXT("osrms.rotation.timescale"),
	TEXT("Optional argument: time scale (1 = real time, 0 = stop). Logs the rotation status."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (UOSRMSRotationSubsystem* Subsystem = World ? World->GetSubsystem<UOSRMSRotationSubsystem>() : nullptr)
			{
				if (Args.Num() > 0)
				{
					Subsystem->SetTimeScale(FCString::Atod(*Args[0]));
				}
				Subsystem->LogStatus();
			}
		}));