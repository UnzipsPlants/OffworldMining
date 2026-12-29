#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "OSRMSRotationSubsystem.generated.h"

class AActor;

// Rotates the environment (sun, star sky, target asteroids) around the starter asteroid.
UCLASS(Config = Game)
class UOSRMSRotationSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	void SetTimeScale(double NewTimeScale);
	void LogStatus() const;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	UPROPERTY(Config)
	double RotationPeriodHours = 10.0;

	UPROPERTY(Config)
	double AxisTiltDegrees = 60.0;

	UPROPERTY(Config)
	double AxisAzimuthDegrees = 0.0;

	double TimeScale = 1.0;
	double AngleDegrees = 0.0;

	TMap<TWeakObjectPtr<AActor>, FTransform> BaseTransforms;
};