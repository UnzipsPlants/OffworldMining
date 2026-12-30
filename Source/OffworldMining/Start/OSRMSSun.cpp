#include "OSRMSSun.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"
#include "UObject/UObjectGlobals.h"

#if WITH_EDITOR
#include "Editor.h"
#include "LevelEditorViewport.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogOSRMSSun, Log, All);

namespace
{
	const TCHAR* const SunMaterialPath = TEXT("/Game/SolarMap/Materials/M_Sun.M_Sun");
	const TCHAR* const HaloMaterialPath = TEXT("/Game/SolarMap/Materials/M_SunHalo.M_SunHalo");
	// Used only by this actor, so the solar system overview (which uses M_SunHalo) does not change.
	const TCHAR* const CoronaMaterialPath = TEXT("/Game/SolarMap/Materials/M_SunCorona.M_SunCorona");
	constexpr double EngineSphereRadiusCm = 50.0;
	constexpr double HaloScale = 1.3;

	void SetupVisualMesh(UStaticMeshComponent* Mesh, UStaticMesh* Sphere)
	{
		if (Sphere)
		{
			Mesh->SetStaticMesh(Sphere);
		}
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetCastShadow(false);
		Mesh->SetCanEverAffectNavigation(false);
		Mesh->bAffectDynamicIndirectLighting = false;
		Mesh->bAffectDistanceFieldLighting = false;
	}
}

AOSRMSSun::AOSRMSSun()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;

	LightComponent = CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("SunLight"));
	LightComponent->SetupAttachment(Root);
	LightComponent->SetMobility(EComponentMobility::Movable);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereAsset(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UStaticMesh* Sphere = SphereAsset.Succeeded() ? SphereAsset.Object : nullptr;

	DiscMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SunDisc"));
	DiscMesh->SetupAttachment(Root);
	SetupVisualMesh(DiscMesh, Sphere);

	HaloMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SunHalo"));
	HaloMesh->SetupAttachment(Root);
	SetupVisualMesh(HaloMesh, Sphere);
	HaloMesh->SetTranslucentSortPriority(1);
}

void AOSRMSSun::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	ApplySettings();
}

void AOSRMSSun::BeginPlay()
{
	Super::BeginPlay();
	ApplySettings();
}

#if WITH_EDITOR
void AOSRMSSun::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	ApplySettings();
}
#endif

void AOSRMSSun::ApplySettings()
{
	const double ElevationRad = FMath::DegreesToRadians(static_cast<double>(ElevationDegrees));
	const double AzimuthRad = FMath::DegreesToRadians(static_cast<double>(AzimuthDegrees));
	const FVector ToSun(
		FMath::Cos(ElevationRad) * FMath::Cos(AzimuthRad),
		FMath::Cos(ElevationRad) * FMath::Sin(AzimuthRad),
		FMath::Sin(ElevationRad));

	LightComponent->SetWorldRotation((-ToSun).Rotation());
	LightComponent->SetIntensity(IlluminanceLux);
	LightComponent->SetLightColor(LightColor);
	LightComponent->LightSourceAngle = LightSourceAngleDegrees;
	LightComponent->MarkRenderStateDirty();

	const double DistanceCm = DistanceMeters * 100.0;
	const double DiscRadiusCm = DistanceCm * FMath::Tan(FMath::DegreesToRadians(static_cast<double>(DiscAngularDiameterDegrees) * 0.5));

	DiscMesh->SetRelativeLocation(ToSun * DistanceCm);
	DiscMesh->SetRelativeScale3D(FVector(DiscRadiusCm / EngineSphereRadiusCm));
	HaloMesh->SetRelativeLocation(ToSun * DistanceCm);
	HaloMesh->SetRelativeScale3D(FVector(DiscRadiusCm * HaloScale / EngineSphereRadiusCm));

	if (UMaterialInterface* SunBase = LoadObject<UMaterialInterface>(nullptr, SunMaterialPath, nullptr, LOAD_NoWarn))
	{
		UMaterialInstanceDynamic* SunMaterial = UMaterialInstanceDynamic::Create(SunBase, this);
		SunMaterial->SetScalarParameterValue(TEXT("SunBrightness"), 15.0f * EmissiveScale);
		SunMaterial->SetScalarParameterValue(TEXT("RimBrightness"), 1.0f * EmissiveScale);
		DiscMesh->SetMaterial(0, SunMaterial);
	}
	else
	{
		UE_LOG(LogOSRMSSun, Warning, TEXT("Material %s not found."), SunMaterialPath);
	}

	if (UMaterialInterface* CoronaBase = LoadObject<UMaterialInterface>(nullptr, CoronaMaterialPath, nullptr, LOAD_NoWarn))
	{
		HaloMesh->SetRelativeScale3D(FVector(DiscRadiusCm * CoronaSize / EngineSphereRadiusCm));

		UMaterialInstanceDynamic* CoronaMaterial = UMaterialInstanceDynamic::Create(CoronaBase, this);
		CoronaMaterial->SetScalarParameterValue(TEXT("SunRadius"), static_cast<float>(DiscRadiusCm));
		CoronaMaterial->SetScalarParameterValue(TEXT("CoronaSize"), CoronaSize);
		CoronaMaterial->SetScalarParameterValue(TEXT("CoronaBrightness"), CoronaBrightness * EmissiveScale);
		HaloMesh->SetMaterial(0, CoronaMaterial);
	}
	else if (UMaterialInterface* HaloBase = LoadObject<UMaterialInterface>(nullptr, HaloMaterialPath, nullptr, LOAD_NoWarn))
	{
		UMaterialInstanceDynamic* HaloMaterial = UMaterialInstanceDynamic::Create(HaloBase, this);
		HaloMaterial->SetScalarParameterValue(TEXT("SunRadius"), static_cast<float>(DiscRadiusCm * 0.98));
		HaloMaterial->SetScalarParameterValue(TEXT("GlowWidth"), static_cast<float>(DiscRadiusCm * 0.32));
		HaloMaterial->SetScalarParameterValue(TEXT("HaloBrightness"), 2.0f * EmissiveScale);
		HaloMesh->SetMaterial(0, HaloMaterial);
	}
	else
	{
		UE_LOG(LogOSRMSSun, Warning, TEXT("Material %s not found."), HaloMaterialPath);
	}
}

bool AOSRMSSun::GetCameraWorldCm(FVector& OutLocation) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}

	if (World->IsGameWorld())
	{
		APlayerController* PlayerController = World->GetFirstPlayerController();
		if (PlayerController && PlayerController->PlayerCameraManager)
		{
			OutLocation = PlayerController->PlayerCameraManager->GetCameraLocation();
			return true;
		}
		return false;
	}

#if WITH_EDITOR
	FLevelEditorViewportClient* Client = GCurrentLevelEditingViewportClient;
	if (!Client && GEditor)
	{
		const TArray<FLevelEditorViewportClient*>& Clients = GEditor->GetLevelViewportClients();
		if (Clients.Num() > 0)
		{
			Client = Clients[0];
		}
	}
	if (Client)
	{
		OutLocation = Client->GetViewLocation();
		return true;
	}
#endif
	return false;
}

void AOSRMSSun::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	FVector CameraCm;
	if (GetCameraWorldCm(CameraCm))
	{
		SetActorLocation(CameraCm);
	}
}