#include "OSRMSTargetAsteroidProxy.h"
#include "OSRMSAsteroidFieldSettings.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RandomStream.h"

AOSRMSTargetAsteroidProxy::AOSRMSTargetAsteroidProxy()
{
	PrimaryActorTick.bCanEverTick = false;
	MeshComponent = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Mesh"));
	SetRootComponent(MeshComponent);
	MeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AOSRMSTargetAsteroidProxy::Setup(const FOSRMSAsteroidInfo& Info, UStaticMesh* Mesh, UMaterialInterface* Material,
	const UOSRMSAsteroidFieldSettings& Settings, const FLinearColor& AccentColor, float AccentStrength)
{
	AsteroidId = Info.Id;
	if (Mesh) { MeshComponent->SetStaticMesh(Mesh); }

	// Same asteroid, same rotation, scale and noise every time.
	FRandomStream Stream(Info.Seed ^ 0x5bd1e995);

	SetActorRotation(FRotator(Stream.FRandRange(0.0f, 360.0f), Stream.FRandRange(0.0f, 360.0f), Stream.FRandRange(0.0f, 360.0f)));

	// The meshes are 1 m wide, so the scale is the diameter in meters. Factors of 1.0 or lower keep the mesh
	// inside the bounding sphere that the generator uses.
	const float Lo = float(FMath::Clamp(Settings.AxisScaleMin, 0.1, 1.0));
	const float Hi = float(FMath::Clamp(Settings.AxisScaleMax, double(Lo), 1.0));
	const FVector Factors(Stream.FRandRange(Lo, Hi), Stream.FRandRange(Lo, Hi), Stream.FRandRange(Lo, Hi));
	SetActorScale3D(FVector(Info.DiameterMeters) * Factors);

	if (Material)
	{
		UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Material, this);
		Mid->SetVectorParameterValue(Settings.BaseColorParameterName, Settings.BaseColor);
		Mid->SetVectorParameterValue(Settings.AccentColorParameterName, AccentColor);
		Mid->SetScalarParameterValue(Settings.AccentAmountParameterName, AccentStrength * float(Info.MainPercent) / 100.0f);
		Mid->SetScalarParameterValue(Settings.NoiseSeedParameterName, Stream.FRandRange(0.0f, 100.0f));
		MeshComponent->SetMaterial(0, Mid);
	}
}