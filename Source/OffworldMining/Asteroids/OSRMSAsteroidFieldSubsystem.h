#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "OSRMSAsteroidTypes.h"
#include "OSRMSAsteroidFieldSubsystem.generated.h"

class UOSRMSAsteroidFieldSettings;
class AOSRMSTargetAsteroidProxy;

/**
 * Creates the visible Target Asteroids around the Hive when a game world begins play.
 * Settings in Config/DefaultGame.ini, section [/Script/OffworldMining.OSRMSAsteroidFieldSubsystem].
 */
UCLASS(Config = Game)
class UOSRMSAsteroidFieldSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	void RebuildField();
	void SetScannerRangeMeters(double NewRange);
	void LogAsteroids() const;
	void RunSelfTest() const;

private:
	FVector GetObserverMeters() const;
	const FOSRMSAsteroidClassSetting* FindClassSetting(EOSRMSAsteroidClass Class) const;
	void ClearProxies();
	void UpdateScanStates();

	UPROPERTY(Config)
	FSoftObjectPath SettingsAssetPath;

	UPROPERTY(Config)
	bool bAutoSpawn = true;

	// If not empty, the field is only created in maps whose name contains this text.
	UPROPERTY(Config)
	FString MapNameContains;

	UPROPERTY()
	TObjectPtr<UOSRMSAsteroidFieldSettings> Settings;

	UPROPERTY()
	TArray<TObjectPtr<AOSRMSTargetAsteroidProxy>> Proxies;

	TArray<FOSRMSAsteroidInfo> Active;
	double ScannerRangeMeters = 250.0;
};