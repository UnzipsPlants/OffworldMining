#include "OSRMSStarSky.h"

#include "Camera/PlayerCameraManager.h"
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

DEFINE_LOG_CATEGORY_STATIC(LogOSRMSStarSky, Log, All);

namespace
{
	const TCHAR* const StarSkyMaterialPath = TEXT("/Game/Starter-asteroid/Materials/M_StarSky.M_StarSky");
}

AOSRMSStarSky::AOSRMSStarSky()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

	SphereMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SphereMesh"));
	RootComponent = SphereMesh;

	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereAsset(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (SphereAsset.Succeeded())
	{
		SphereMesh->SetStaticMesh(SphereAsset.Object);
	}

	SphereMesh->SetMobility(EComponentMobility::Movable);
	SphereMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SphereMesh->SetCastShadow(false);
	SphereMesh->SetCanEverAffectNavigation(false);
	SphereMesh->bAffectDynamicIndirectLighting = false;
	SphereMesh->bAffectDistanceFieldLighting = false;
}

void AOSRMSStarSky::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	ApplyMaterial();
}

void AOSRMSStarSky::BeginPlay()
{
	Super::BeginPlay();
	ApplyMaterial();
}

#if WITH_EDITOR
void AOSRMSStarSky::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	ApplyMaterial();
}
#endif

void AOSRMSStarSky::ApplyMaterial()
{
	// The engine sphere has a radius of 50 cm, so the scale is the radius in meters times 2.
	SphereMesh->SetWorldScale3D(FVector(SkyRadiusMeters * 2.0));

	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, StarSkyMaterialPath, nullptr, LOAD_NoWarn);
	if (!Base)
	{
		UE_LOG(LogOSRMSStarSky, Warning, TEXT("Material %s not found; create M_StarSky first."), StarSkyMaterialPath);
		return;
	}

	SkyMaterial = UMaterialInstanceDynamic::Create(Base, this);
	SkyMaterial->SetScalarParameterValue(TEXT("SkyBrightness"), SkyBrightness);
	SkyMaterial->SetVectorParameterValue(TEXT("UVTint"), UVTint);
	SphereMesh->SetMaterial(0, SkyMaterial);
}

bool AOSRMSStarSky::GetCameraWorldCm(FVector& OutLocation) const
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

void AOSRMSStarSky::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	FVector CameraCm;
	if (GetCameraWorldCm(CameraCm))
	{
		SetActorLocation(CameraCm);
	}
}