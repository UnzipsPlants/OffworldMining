#include "OSRMSAsteroidFieldSettings.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

UOSRMSAsteroidFieldSettings::UOSRMSAsteroidFieldSettings()
{
	ProxyMesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(TEXT("/Engine/BasicShapes/Sphere.Sphere")));
	ProxyMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")));

	// [Assumption] weights and colours are test values. Final classes follow the most needed resources.
	FOSRMSAsteroidClassSetting IronSetting;
	IronSetting.Class = EOSRMSAsteroidClass::Iron;
	IronSetting.Weight = 40.0f;
	IronSetting.Color = FLinearColor(0.9f, 0.08f, 0.04f);
	IronSetting.AccentStrength = 1.0f;

	FOSRMSAsteroidClassSetting CopperSetting;
	CopperSetting.Class = EOSRMSAsteroidClass::Copper;
	CopperSetting.Weight = 30.0f;
	CopperSetting.Color = FLinearColor(1.0f, 0.4f, 0.02f);
	CopperSetting.AccentStrength = 1.0f;

	// Carbon has no accent: it stays fully grey. The scan shows the class.
	FOSRMSAsteroidClassSetting CarbonSetting;
	CarbonSetting.Class = EOSRMSAsteroidClass::Carbon;
	CarbonSetting.Weight = 30.0f;
	CarbonSetting.Color = FLinearColor(0.18f, 0.18f, 0.18f);
	CarbonSetting.AccentStrength = 0.0f;

	ClassSettings = { IronSetting, CopperSetting, CarbonSetting };
}